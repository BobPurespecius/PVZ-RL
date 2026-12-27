// Shared policy readout. Inputs are public board summaries and visible candidate attributes.
// The replay scheduler is training-only. Gameplay never receives a seed as a feature.
namespace all34 {
using X=std::array<double,100>;
using B=std::array<double,kActions+kCells>;
constexpr int hidden=24;
double net[hidden][102],bias,scale;
int limit=0;
void upload(std::istream& in){
    if(!(in>>scale>>bias))throw std::runtime_error("scale");
    for(auto& l:net)for(double& v:l)if(!(in>>v)||!std::isfinite(v))throw std::runtime_error("head");
    Send("{\"ok\":true}");
}
double infer(const X& x){
    double y=bias;
    for(auto& l:net){
        double z=l[100];
        for(int i=0;i<100;i++)z+=x[i]*l[i];
        y+=l[101]*(z>0?z:0.);
    }
    return y;
}
struct Obs {
    struct Row{double hp=0.,n=0.,x=11.,top=0.,urgency=0.,plants=0.,front=0.,danger=0.,bite=0.;};
    Row rows[6];
    double seen[10]{},cd[10]{};
    X x{};
    Obs(Board& b){
        int scene=(kLevel-1)/10;
        x[scene]=1.;
        x[5]=multiplier*.2;
        x[6]=double(b.mCurrentWave)/b.mNumWaves;
        x[7]=b.mMainCounter*.00002;
        x[8]=std::min(2.,(b.mSunMoney+b.CountSunBeingCollected())/300.);
        x[9]=b.mNumWaves/30.;
        for(int k=0;k<10;k++){
            double d=CoolingTicks(b.mSeedBank->mSeedPackets[k])*.01;
            cd[k]=d;x[10+k]=1./(1.+d*.2);
        }
        for(auto p:b.mPlants){
            if(p->mDead||p->mRow<0||p->mRow>=6)continue;
            int k=PlantKind(p->mSeedType);
            if(k>=0&&k<10){seen[k]++;x[20+k]+=.125;}
            auto& r=rows[p->mRow];r.plants++;
            r.front=std::max(r.front,p->mPlantCol+1.);
        }
        for(auto z:b.mZombies){
            if(!CanBreach(*z)||z->mRow<0||z->mRow>=6)continue;
            double pos=ZombieX(*z);
            if(pos>10.5||Fogged(b,z->mRow,std::clamp(int(pos),0,8)))continue;
            auto& r=rows[z->mRow];
            double hp=(z->mBodyHealth+std::max(0,z->mShieldHealth)+std::max(0,z->mHelmHealth))/1200.;
            r.n++;r.hp+=hp;
            if(r.x>pos){r.x=pos;r.top=hp;}
            r.bite+=z->mIsEating;
            r.urgency+=hp*std::max(0.,1.-pos*.2);
            r.danger+=std::max(0.,1.-pos*.25);
        }
        for(int r=0;r<6;r++){
            auto& a=rows[r];
            x[30+r]=a.hp/4;x[36+r]=a.n/6;x[42+r]=a.x/10;x[48+r]=a.plants/8;
            x[54]=std::max(x[54],a.urgency);
            x[55]+=a.danger*.2;x[56]+=a.hp/15.;x[57]+=a.bite/5.;
            x[58]+=a.plants/45.;x[59]=std::max(x[59],a.danger);
        }
    }
    X describe(Board& b,int a,double score,double peak,int order){
        X v=x;int k=a?(a-1)/54:-1;
        v[60+k+1]=1.;v[73]=std::clamp(score/10.,-3.,3.);
        v[74]=std::clamp((score-peak)/2.,-3.,0.);v[75]=order*.5;
        if(!a)return v;
        int c=(a-1)%9,r=(a-1)%54/9;
        auto& row=rows[r];
        v[76]=c/8.;v[77]=(r-2.5)/3.;v[78]=b.IsPoolSquare(c,r);v[79]=Fogged(b,r,c);
        v[80]=row.hp/4;v[81]=row.n/6;v[82]=row.x/10.;v[83]=row.top;
        v[84]=row.urgency;v[85]=row.bite/3.;v[86]=row.plants/8.;v[87]=row.front/9.;
        v[88]=(row.x-c-.5)/10;v[89]=row.danger;
        if(k<10){
            v[90]=seen[k]/8;v[91]=cd[k]/50;
            int kind=int(kSeeds[k]);
            v[92]=kind==1||kind==9;v[93]=kind==16||kind==33;
            v[94]=kind==2||kind==15||kind==20;v[95]=kind==29;
            v[96]=kind==35;v[97]=kind==4||kind==17;
            v[98]=kind==14;v[99]=kind==48;
        }
        return v;
    }
};
struct Scheduler{
    int flags,target=-1,overrides=0;
    std::vector<std::pair<int,int>> path;
    std::ostringstream tape,changes;
    int logged=0,changed=0;
    Scheduler(std::istream& in,int f):flags(f){
        tape<<std::setprecision(5);
        if(f&4){
            int n;if(!(in>>target>>n)||n<0||n>20)throw std::runtime_error("schedule");
            while(n--){int t,a;if(!(in>>t>>a))throw std::runtime_error("schedule");path.emplace_back(t,a);}
        }
    }
    int step(Board& b,const B& s,int first){
        const int t=b.mMainCounter;
        int a[3]={first,-1,-1};int count=1;
        for(int k=0;k<int(s.size());k++)if(k!=first&&s[k]>-1e5&&s[k]>=s[first]-2.){
            if(a[1]<0||s[k]>s[a[1]]){a[2]=a[1];a[1]=k;}
            else if(a[2]<0||s[k]>s[a[2]])a[2]=k;
        }
        if(a[1]>=0)count++;if(a[2]>=0)count++;
        bool logging=(flags&2)&&(t%500==0||first||((t%250==0)&&count>1));
        for(auto [ft,fa]:path)if(t==ft)logging=true;
        if(target>=0&&t>=target)logging=true;
        int result=first;
        if(logging||((flags&8)&&count>1)){
            Obs o(b);
            double best=-1e10,baseline=0,selected=0;
            if(logging){
                if(logged++)tape<<',';
                tape<<'['<<t<<','<<b.mCurrentWave<<','<<confirmedKills<<','<<totalDamage<<','<<strictPrefix<<','<<b.mSunMoney+b.CountSunBeingCollected()<<",[";
                for(int j=0;j<60;j++)tape<<(j?",":"")<<o.x[j];
                tape<<"],[";
            }
            for(int i=0;i<count;i++){
                X z=o.describe(b,a[i],s[a[i]],s[first],i);
                double shift=(flags&8)&&count>1?scale*std::tanh(infer(z)):0.;
                if(i==0)baseline=shift;
                if(s[a[i]]+shift>best){best=s[a[i]]+shift;result=a[i];selected=shift;}
                if(logging){
                    tape<<(i?",[":"[")<<a[i]<<','<<s[a[i]];
                    for(int j=60;j<100;j++)tape<<','<<z[j];
                    tape<<']';
                }
            }
            if(logging)tape<<"]]";
            if(result!=first){
                overrides++;
                if(changed++<32)changes<<(changed==1?"[":",[")<<t<<','<<first<<','<<result<<','<<s[first]-s[result]<<','<<selected-baseline<<']';
            }
        }
        for(auto [ft,fa]:path)if(t==ft){result=fa;}
        return result;
    }
};
}
