// 5-9 joint solver derived from conversion_ef26cb74450ae422. Seconds, cells, pixels.
// The game remains authoritative. No future roster, timer, or RNG is passed here.
#include <algorithm>
#include <array>
#include <queue>
#include <cmath>
#include <cstdint>
#include <vector>
using namespace std;
namespace {
using Mask=uint64_t;
constexpr int N=128,D=5;
Mask bit(int i){return Mask(1)<<i;}
double snap(double x){return ceil(2*x-1e-8)*.5;}
struct Z{
 int k,r;double x,speed,hp,edge,X,Y,w,h;
 bool submerged,air,jump,pogo,flying,sled,water,throwing,eating;
 bool crush()const{return k==20||k==30||k==31;}
};
struct Card{int id,cost;double cool,reload;Mask sites;};
struct Job{int k,i;};
struct Path{
 double expiry[54]{},potEnd[54]{},damage=0;
 double lethal[N]{},release[N]{},newPhase=1.5;
 double hp[N]{},hold[N]{},cd[8]{},at[D]{},time=0,spend=0;
 int acts[D]{},n=0,removed=-1,removeType=-1,mask=0;
 Mask exposed=0,used=0,pads=0,protectedCells=0;
};
struct Risk{int left=0,rows=0;double mass=0,urgent=0,assets=0,expected=0,breach=60.;};
struct Node{Path p;Risk v;};
struct Solver{ double* carry=nullptr;
 double *conversions=nullptr;
 const double *orders=nullptr;
 double *trace=nullptr;
 int nr,nc,nz=0,np;Card c[8];Z z[N];
 double bank;const double *xy,*plants,*shots,*funds;int nf;
 Mask water=0,roof=0,threat=0;Mask cover[54]{};
 double deadline[54],raid[54],asset[54]{};
 double throwThreshold[N]{},pop[N]{},rawVelocity[N]{};
 int thief[54]{},landing[N]{};
 static double vehicleRear(int kind){
    // Last X with >=20px overlap. Body origin is ZombieX*80 - 20.
    if(kind==30||kind==20)return -.6625;
    if(kind==31)return .3875;
    if(kind==29)return .375;
    return .25;
 }
 static double biteEdge(int kind){
    // ZombieX=(mPosX+60-40)/80, 20px of overlap with the 60px plant.
    if(kind==29)return 1.25;
    if(kind==32)return .75;
    if(kind==31)return 1.75;
    return 1.125;
 }
 int cut[54]{},after[54]{},first[1001]{};
 double hit(const Path&p,int j,int col)const{
    const Z&a=z[j];double t=(a.x-col-biteEdge(a.k))/a.speed;
    return t<0?t:t+p.hold[j];
 }
 double end(const Path&p,int j)const{return (z[j].x-z[j].edge)/z[j].speed+p.hold[j];}
 double until(const Path&p,int i)const{
    return aerial?min(p.expiry[i],p.potEnd[i]):deadline[i];
 }
 bool circle(int j,int i,double t,double radius,double off=0)const{
    const auto&a=z[j];
    double dx=a.X-a.speed*80*t-xy[2*i]-off,dy=a.Y-xy[2*i+1]+slope(80*a.x+20.-80*a.speed*t)-slope(80*a.x+20.);
    dx=max({0.,dx,-dx-a.w});dy=max({0.,dy,-dy-a.h});
    return dx*dx+dy*dy<=radius*radius;
 }
 // Included inside either solver. All times are seconds from this observation.
// One shared contact estimate per square. Paths record only exposed squares.
// Delays change urgency, never HP, projectile collisions, or the number of kills.
struct Window {
    double loss=1000,delay=0,arrival=1000;
    int front=-1;
};
Window open[54];
Mask present=0, topped=0;
Window window(const Path& p,int i,double t,double hp,double age)const{
    int col=i%9;
    double stop=1000,arrival[N],first=1000;
    int front=-1,count=0;
    for(int j=0;j<nz;++j){
        const auto &a=z[j];
        if(a.r!=i/9 || p.hp[j]<=0 || a.air || a.sled || a.submerged || a.jump)continue;
        if(a.crush()||pop[j]>0||a.k==28)continue;
        // Plain attack box [20,70], plant [10,70], overlap >=20.
        // ZombieX is measured at x+60, so first bite is (70-20-20+60)/80.
        double edge=biteEdge(a.k);
        double x=a.x-col-a.speed*max(0.,t-p.hold[j]);
        if(x<.25)continue;
        double eta=max(t,(a.x-col-edge)/a.speed+p.hold[j]);
        if(eta>=stop||eta>30)continue;
        if(eta<first){first=eta;front=j;}
        arrival[count++]=max(eta,t+max(0.,1.-age));
    }
    if(!count||first>=stop)return {stop,0,1000,-1};
    // Plant::PlantInitialize, Zombie::EatPlant. StartEating precedes the
    // invulnerability check. Integrate staggered arrivals at 100 HP/s each.
    sort(arrival,arrival+count);
    double loss=arrival[0]+3.*hp;
    for(int k=1;k<count&&arrival[k]<loss;k++)
        loss=arrival[k]+(loss-arrival[k])*k/(k+1);
    loss=min(stop,loss);
    return {loss,max(0.,loss-first),first,front};
}
void initSupports(const Path&p,const double* tab,int count){
    for(int j=0;j<count;++j){
        auto v=tab+5*j;int i=int(v[1]);
        if(v[0]==16||v[0]==33){
            present|=bit(i);
            open[i]=window(p,i,0,v[2],v[4]);
        }else topped|=bit(i);
    }
    Mask fresh=(water|roof)&~present;
    while(fresh){
        int i=__builtin_ctzll(fresh);fresh&=fresh-1;
        open[i]=window(p,i,0,1,0);
    }
}
double lossAt(const Path&p,int i)const{
    if(aerial)return p.potEnd[i]; // event queue accounts for interrupted feeding
    if(p.pads&bit(i)){
        for(int j=0;j<p.n;++j)if((p.acts[j]-1)%54==i){
            if(p.at[j]>0)return window(p,i,p.at[j],1,0).loss;
            break;
        }
    }
    return open[i].loss;
}
double pauseAt(const Path&p,int j,bool forecast)const{
    // Count the nearest chew only. Do not stack multiple prospective bait
    // placements, or credit the exposed-base pause after covering the cell.
    Mask cells=p.exposed&(Mask(511)<<(9*z[j].r));
    double dt=0;
    while(cells){
        int i=__builtin_ctzll(cells);cells&=cells-1;
        Window w=open[i];
        if(p.pads&bit(i)){
            for(int k=0;k<p.n;k++)if((p.acts[k]-1)%54==i){
                if(p.at[k]>0)w=window(p,i,p.at[k],1.,0.);
                break;
            }
        }
        if(w.front!=j || (!forecast && w.arrival>.5))continue;
        double stop=w.loss;
        // An upper card stops the bare-base clock at its own placement.
        // Keep time already gained, including a bite before an explosive.
        if(p.used&bit(i)){
            for(int k=0;k<p.n;k++)if((p.acts[k]-1)%54==i){
                int id=c[(p.acts[k]-1)/54].id;
                if(id!=16&&id!=33){stop=min(stop,p.at[k]);break;}
            }
        }
        dt=max(dt,min(w.delay,stop-w.arrival));
    }
    return dt;
}

 // Included inside the isolated roof Solver. All time quantities are seconds.
// Only visible packets and the estimated attack clock enter this forecast.
struct AirEvent {
    double t;
    int from,cell; // from >=0 launch, -1 descending ball, -2 bungee
    bool operator<(const AirEvent& b)const{return t>b.t;}
};
struct Tile {
    int kind=-1,hp=-1,pot=-1;
    double born=0,base=0,stop=1000;
    bool upper(double t)const{return hp>=0&&born<=t&&t<stop;}
    bool lower(double t)const{return pot>=0&&base<=t&&t<stop;}
};
double nextBall[N]{},dive[54]{};
int rounds[N]{};
bool aerial=false;
bool blast[54]{};
Mask dropping=0;
Path initial{};
double income(const Path&p,double now)const {
    auto cycles=[](double age){
        if(age<=3)return 0.;
        return age<12.5?(age-3)/9.5:1.+max(0.,age-26.5)/24.25;
    };
    double diff=0.;
    for(int j=0;j<np;j++){
        auto v=plants+5*j;
        if(v[0]!=1)continue;
        const int i=int(v[1]);
        double base=cycles(v[4]+max(0.,min(now,until(initial,i))-.5));
        double after=p.removed==i&&p.removeType==1?cycles(v[4]):
            cycles(v[4]+max(0.,min(now,until(p,i))-.5));
        diff+=after-base;
    }
    for(int j=0;j<p.n;j++){
        int a=p.acts[j]-1;
        if(c[a/54].id!=1)continue;
        diff+=cycles(max(0.,min(now,until(p,a%54))-p.at[j]-.5));
    }
    return 25.*floor(diff+1e-8);
}
mutable double paid[54][2];
void attacks(Path&p,const double*stopFire=nullptr,const double*priorLoss=nullptr)const {
    // Evaluate all already planted and planned layers in chronological order.
    Tile board[54];
    p.damage=0;
    for(auto &a:paid)a[0]=a[1]=0;
    auto charge=[&](int i,bool top,double amount,double cap){
        double &spent=paid[i][top];
        double add=min(amount,max(0.,cap-spent));spent+=add;p.damage+=add;
    };
    for(int i=0;i<54;i++){
        p.expiry[i]=p.potEnd[i]=board[i].stop=deadline[i];
    }
    Mask umbrellas=0;
    auto insert=[&](int id,int i,double t,int hp){
        Tile &v=board[i];
        if(id==33){v.pot=hp;v.base=t;return;}
        v.kind=id;v.hp=hp;v.born=t;
        if(id==37)umbrellas|=bit(i);
    };
    for(int b=0;b<np;b++){
        auto u=plants+5*b;
        if(u[1]==p.removed&&u[0]==p.removeType)continue;
        insert(int(u[0]),int(u[1]),0,int(round(u[2]*300)));
    }
    for(int b=0;b<p.n;b++){
        int a=p.acts[b]-1;
        insert(c[a/54].id,a%54,p.at[b],300);
    }
    auto shielded=[&](int i,double t){
        Mask m=cover[i]&umbrellas;
        while(m){
            int j=__builtin_ctzll(m);m&=m-1;
            if(board[j].upper(t))return true;
        }
        return false;
    };
    // Losses from contact in the previous chronological pass limit umbrellas too.
    if(priorLoss)for(int i=0;i<45;i++)if(board[i].kind==37)board[i].stop=min(board[i].stop,priorLoss[i]);
    priority_queue<AirEvent> events;
    int ammo[N]{};
    double approach[N]{},launchX[N]{};
    for(int j=0;j<nz;j++)if(z[j].k==30){
        const auto &a=z[j];
        approach[j]=a.throwing?0.:max(0.,(a.x-8.375)/a.speed);
        launchX[j]=a.x-approach[j]*a.speed;
        ammo[j]=rounds[j];
        if(ammo[j]>0)events.push({approach[j]+nextBall[j],j,-1});
        else if(a.throwing)p.hold[j]=max(p.hold[j],max(0.,nextBall[j]-2.5));
    }
    for(Mask m=dropping;m;m&=m-1){
        int i=__builtin_ctzll(m);
        if(dive[i]>=-3.)events.push({max(0.,dive[i]),-2,i});
    }
    for(int k=0;k<nf;k++){
        auto b=shots+10*k;
        if(b[9]>=0||b[7]<=0)continue;
        double t=flightTime(40+80*b[1],b[8],b[5],b[6],60);
        int col=int(floor(b[1]+b[8]*1.25*t));
        if(col>=0&&col<9)events.push({t,-1,int(b[0])*9+col});
    }
    while(!events.empty()){
        auto e=events.top();events.pop();
        int j=e.from,i=e.cell;double t=e.t;
        if(j>=0){
            if(stopFire&&stopFire[j]>0&&t>=stopFire[j]){
                // Death during reload cancels the launch, not the earlier stop.
                p.hold[j]=max(p.hold[j],max(0.,stopFire[j]-approach[j]));
                continue;
            }
            int start=z[j].r*9;
            for(int k=start;k<start+9;k++){
                // mX >= plant.mX+100; ZombieX uses mPosX+60.
                if(launchX[j]<k%9+2.)break;
                if(board[k].upper(t)||board[k].lower(t)){i=k;break;}
            }
            if(i<0){
                // Empty lane. Move until another planned plant can attract fire.
                double future=1000;
                for(int k=start;k<start+9;k++){
                    auto &v=board[k];double born=min(v.hp>=0?v.born:1000.,v.pot>=0?v.base:1000.);
                    if(born>t&&launchX[j]-(born-t)*z[j].speed>=k%9+2.)future=min(future,born);
                }
                if(future<1000){launchX[j]-=(future-t)*z[j].speed;approach[j]+=future-t;events.push({future+.9,j,-1});}
                continue;
            }
            double origin=launchX[j]*80-20+113;
            double vx=-max(40.,origin-(xy[2*i]-40)-20.)/120.;
            double vz=(xy[2*i+1]-40-(z[j].Y+13-44))/120.-7.;
            events.push({t+flightTime(origin,vx,0,vz,60),-1,i});
            p.hold[j]=max(p.hold[j],t-approach[j]+(ammo[j]>1?2.1:.5));
            if(--ammo[j]>0)events.push({t+3.,j,-1});
            continue;
        }
        auto &v=board[i];
        if(j==-2){
            // A newly deployed umbrella cannot undo an earlier landing.
            if(dive[i]>=0&&shielded(i,t))continue;
            double lift=max(0.,dive[i]+3.);
            int b=thief[i]-1;
            if(b>=0&&stopFire&&stopFire[b]>0&&stopFire[b]<=lift)continue;
            events.push({lift,-3,i});continue;
        }
        if(j==-1&&shielded(i,t))continue;
        bool upper=v.upper(t);
        if(!upper&&!v.lower(t)){
            if(j==-3&&t>=0)p.damage+=.25; // possible air drop
            continue;
        }
        int &hp=upper?v.hp:v.pot;
        double value=upper?(v.kind==39?3.:v.kind==32?1.:v.kind==1?.5:1.):.25;
        if(j==-3){
            hp=-1;
            charge(i,upper,value,value);
        }else{
            // Ordinary Plant::Update removes only strictly negative HP.
            hp-=75;charge(i,upper,value*.2,value);
        }
        if(hp<0){
            if(upper)p.expiry[i]=min(p.expiry[i],t);
            else p.potEnd[i]=min(p.potEnd[i],t);
        }
    }
    for(int i=0;i<45;i++)if(blast[i]){
        const auto &v=board[i];
        if(v.pot>=0&&v.base<deadline[i])charge(i,false,.25,.25);
        if(v.hp>=0&&v.born<deadline[i]){double value=v.kind==39?3.:v.kind==1?.5:1.;charge(i,true,value,value);}
    }
    // No unconditional crush deadlines. Resolve ground contact in the same
    // event loop as projectile impacts, including on a second pass.
}

 Risk risk(const Path&p,bool forecast=true)const{
    Risk v;
    for(int j=0;j<nz;j++)if(p.hp[j]>.01&&z[j].k!=28){
        ++v.left;v.rows|=1<<z[j].r;
        double dt=0.,sec=max(.1,end(p,j)+dt);v.breach=min(v.breach,sec);
        v.mass+=(1.+min(3.,p.hp[j]/300.))*(1.+12./max(2.,sec));
        // A short deadline matters even for an unarmoured contact. Preserve a cutoff
        // for already-lost contacts so that hopeless rows cannot dominate all others.
        double margin=max(0.,1.-sec/30.);
        v.urgent+=margin*(1+min(1.,p.hp[j]/300.))+max(0.,min(1.,(3.5-z[j].x)/2.))*(1.-min(1.,(p.hold[j]+dt)/20.));
        // Conditional exposure, not an extra visible target. A lethal hit
        // before release and a release after crossing half HP are uncertain.
    }
    // The imp is independent once released. A lethal blow during wind-up
    // cancels the pending throw; a later one cannot recall an airborne imp.
    for(int j=0;j<nz;j++)if(p.release[j]>0)
        v.urgent+=max(0.,1.-(p.release[j]+2.75/.35+2.)/30.);
    v.assets=p.damage;
    if(p.removed>=0){
        for(int b=0;b<np;b++){
            const auto u=plants+5*b;
            if(int(u[1])!=p.removed || int(u[0])!=p.removeType)continue;
            const int id=p.removeType;
            const double value=id==33?.25:id==1?.5:id==39?3.:1.;
            v.assets+=value*clamp(u[2],0.,1.);
            break;
        }
    }
    return v;
 }
 // Travel to the descending collision height, with the engine's semi-implicit integration.
 static double land(double height,double vel,double acc,double limit){
    double b=vel+.5*acc;
    return ceil((-b+sqrt(max(0.,b*b+2*acc*(limit-height))))/acc)/100.;
 }
// Inside the frozen roof4 Solver. Time is relative to the current observation.
// A cast can reserve an aim point, never damage. All damage is applied at impact.
enum Phase { GLIDE, HIT, LAND, BLAST, MINE, DECAY, POP, RELEASE, CONTACT, SMASH, CHEW, LOCK, LEAP, LAUNCH };
struct Event {
    double at;
    Phase phase;
    int cell, target;
    double arg, extra, dx;
    bool operator<(const Event& o) const {
        if(at!=o.at)return at>o.at;
        if(phase!=o.phase)return phase>o.phase;
        if(cell!=o.cell)return cell>o.cell;
        return target>o.target;
    }
};
// Projectile.cpp UpdateLobMotion/UpdateMotion: vertical position follows
// semi-implicit acceleration and subtracts the change in Board roof height.
static double slope(double x){return max(0.,440.-x)*.25;}
static double flightTime(double x,double dx,double z0,double vz,double limit){
    // The last portion of the trajectory may pass the roof break.
    double d=land(z0,vz,.115,limit);
    for(int it=0;it<4;it++){
        double next=land(z0+slope(x)-slope(x+dx*max(0.,100*d-1)),vz,.115,limit+.00001);
        if(next==d)break;
        d=next;
    }
    return d;
}
void pass(Path& p,const double *priorDeath,const double*priorLoss) const {
    for(int j=0;j<nz;j++){
        p.hp[j]=z[j].hp;p.lethal[j]=p.release[j]=0;
        p.hold[j]=z[j].k==30?0.:initial.hold[j];
    }
    if(aerial)attacks(p,priorDeath,priorLoss);
    if(!nz)return;
    // Keep temporary storage on the worker thread, not in the search nodes.
    static thread_local vector<Event> events;
    events.clear();
    auto push=[&](double t,Phase type,int cell,int j,double v=0,double u=0,double dx=0){
        if(t>60)return;
        events.push_back({t,type,cell,j,v,u,dx});push_heap(events.begin(),events.end());
    };
    // A pause starts only when the attacker actually reaches a live layer.
    double rest[N]{},since[N]{},low[N]{},chewEnd[54]{},lastChew[54]{};
    bool busy[N]{},throwing[N]{};
    int biting[N],count[54]{},generation[54]{},type[54]{};
    bool locked[54]{};Mask pots=0;double armed[54]{},born[54]{},health[54]{},base[54]{},pot[54]{};
    fill_n(biting,N,-1);fill_n(type,54,-1);
    auto insert=[&](int k,int i,double t,double hp){
        if(k==33){pots|=bit(i);pot[i]=hp;base[i]=t;}
        else{type[i]=k;health[i]=hp;born[i]=t;}
    };
    for(int b=0;b<np;b++){
        auto v=plants+5*b;int i=int(v[1]),id=int(v[0]);
        if(i!=p.removed||id!=p.removeType)insert(id,i,-v[4],v[2]*300.);
    }
    for(int u=0;u<p.n;u++){
        int a=p.acts[u]-1;insert(c[a/54].id,a%54,p.at[u],300);
    }
    auto spent=[&](int j,double t){
        return max(0.,(busy[j]?min(t,since[j]):t)-p.hold[j]-rest[j]);
    };
    auto stopped=[&](int j,double t){return busy[j]||t<p.hold[j];};
    auto left=[&](int j,double t){return z[j].X-80*z[j].speed*spent(j,t);};
    auto live=[&](int j,double t){
        if(z[j].k==28)return p.hp[j]>0&&t<dive[landing[j]]+3.;
        return p.hp[j]>0&&!z[j].air&&
        z[j].x-z[j].speed*spent(j,t)>z[j].edge;};
    auto approach=[&](int j,double x){
        return z[j].X<=x?0.:(z[j].X-x)/(80*z[j].speed)+p.hold[j]+rest[j];
    };
    auto upper=[&](int i,double t){return health[i]>0&&born[i]<=t&&t<p.expiry[i];};
    auto lower=[&](int i,double t){return pot[i]>0&&base[i]<=t&&t<p.potEnd[i];};
    auto freeze=[&](int j,double t){busy[j]=true;since[j]=t;};
    auto resume=[&](int j,double t){
        if(busy[j])rest[j]+=max(0.,t-max(since[j],p.hold[j]));
        busy[j]=false;biting[j]=-1;
    };
    auto walk=[&](int j,double t){
        auto &a=z[j];
        if(!live(j,t)||busy[j]||pop[j]>0||a.jump||a.sled||a.k==28)return;
        double x=a.x-a.speed*spent(j,t);
        for(int i=a.r*9+8;i>=a.r*9;i--){
            if(!health[i]&&!pot[i])continue;
            int col=i%9;
            double eta=a.k==30||a.k==20?approach(j,xy[i*2]):
                       (a.x-col-biteEdge(a.k))/a.speed+p.hold[j]+rest[j];
            double at=max(t,eta);
            if(!upper(i,at)&&!lower(i,at)){
                double birth=min(health[i]?born[i]:1000.,pot[i]?base[i]:1000.);
                if(birth<at||(!upper(i,birth)&&!lower(i,birth)))continue;
                at=birth;
            }
            double reach=vehicleRear(a.k);
            if(x<col+reach||a.x-a.speed*spent(j,at)<col+reach)continue;
            push(at,CONTACT,i,j);return;
        }
    };
    // Zombie::EatPlant first stops movement, then checks immunity.
    auto protectedBite=[&](int i,double t){
        return type[i]==2||(type[i]==4&&t>=armed[i])||(type[i]==17&&locked[i]);
    };
    auto refresh=[&](int i,double t){
        if(count[i]>0){
            double stop=t;
            if(chewEnd[i]>0){
                if(protectedBite(i,lastChew[i]))stop=lastChew[i];
                if(type[i]==4)stop=min(stop,armed[i]);
            }
            double loss=100.*count[i]*max(0.,stop-lastChew[i]);
            if(chewEnd[i]>0)health[i]=max(0.,health[i]-loss);
            else pot[i]=max(0.,pot[i]-loss);
        }
        lastChew[i]=t;
    };
    auto schedule=[&](int i,double t){
        ++generation[i];if(!count[i])return;
        bool top=upper(i,t);
        chewEnd[i]=top;
        lastChew[i]=max(t,top?born[i]:base[i]+1.);
        double when=lastChew[i]+(top?health[i]:pot[i])/(100.*count[i]);
        if(top&&(protectedBite(i,t)||(type[i]==4&&when>=armed[i])))when=1000.;
        double expiry=top?p.expiry[i]:p.potEnd[i];
        if(!top&&health[i]>0&&born[i]>t)expiry=min(expiry,born[i]);
        push(min(when,expiry),CHEW,i,generation[i]);
    };
    auto leave=[&](int j,double t){
        int i=biting[j];if(i<0)return;
        refresh(i,t);--count[i];resume(j,t);schedule(i,t);
    };
    auto consume=[&](int i,double t){
        if(count[i])refresh(i,t);
        p.expiry[i]=min(p.expiry[i],t);health[i]=0.;
        if(count[i])schedule(i,t);
    };
    auto vehicle=[&](int j){return z[j].k==30||z[j].k==20;};
    auto trigger=[&](int j,double t){
        if(vehicle(j)&&p.hp[j]>0&&p.hp[j]<200&&!low[j]){
            // E[3 damage with probability 1/5 per native tick] = 60 HP/s.
            low[j]=t+.00001;push(t+p.hp[j]/60.,DECAY,-1,j);
        }
        if(!throwing[j]&&throwThreshold[j]&&p.hp[j]>0&&p.hp[j]<throwThreshold[j]&&
           (z[j].x-z[j].speed*spent(j,t))*80.-20.>400.&&!busy[j]){
            throwing[j]=true;freeze(j,t);push(t+1.,RELEASE,-1,j);
        }
    };
    auto hurt=[&](int j,double dmg,double t){
        if(!live(j,t)||pop[j]>0)return;
        if(low[j]){dmg+=60.*max(0.,t-low[j]+.00001);low[j]=t+.00001;}
        p.hp[j]-=dmg;
        if(p.hp[j]<=0){
            p.hp[j]=0;p.lethal[j]=max(.001,t);
            leave(j,t);
        }else if(low[j])push(t+p.hp[j]/60.,DECAY,-1,j);
        else trigger(j,t);
    };
    for(int j=0;j<nz;j++){
        if(z[j].k==28){freeze(j,0);continue;}
        if(pop[j]>0){freeze(j,0);push(pop[j],POP,-1,j);continue;}
        trigger(j,0);walk(j,0);
    }
    auto squash=[&](int i,double from,double age){
        double when=1000;
        for(int j=0;j<nz;j++){
            auto&a=z[j];if(a.r!=i/9||!live(j,from)||a.flying||a.sled||a.jump)continue;
            if(left(j,from)+a.w<xy[2*i]-20)continue;
            double reach=xy[2*i]+25+(a.eating&&stopped(j,from)?110.:70.);
            when=min(when,max(from,approach(j,reach)));
        }
        if(when<until(p,i))push(when,LOCK,i,-1,when==0?age:0.);
    };
    // GetPlantAttackRect = [centre-40, centre+15]. Only eating
    // extends acquisition by 30 px. It never extends DoSpecial's radius.
    auto mineEdge=[&](int j){return biting[j]>=0?45.:15.;};
    auto mine=[&](int i,double from,double ready,double life){
        double first=1000;int who=-1;
        for(int j=0;j<nz;j++){
            auto&a=z[j];if(a.r!=i/9||!live(j,from)||a.jump||a.sled||a.k==28)continue;
            if(left(j,from)+a.w<xy[2*i]-(biting[j]>=0?70.:40.))continue;
            // Resolve the bite or crush before crediting a later armed explosion.
            double contact=max(from,approach(j,xy[2*i]+(a.crush()?0.:mineEdge(j))));
            if(busy[j]&&left(j,from)>xy[2*i]+(a.crush()?0.:mineEdge(j))+.01)contact=max(contact,from+.5);
            if(contact<first){first=contact;who=j;}
        }
        if(who>=0&&first<until(p,i)+.001)push(first,MINE,i,who,ready,life);
    };
    auto lob=[&](double t,int i,double x,double dx,double z0,double vz,double dmg){
        double dt=flightTime(x,dx,z0,vz,dmg==80?-35:-30);
        double ground=flightTime(x,dx,z0,vz,80);
        // UpdateLobMotion tests collision before mX is advanced.
        push(t+dt,GLIDE,i,max(0,int(round((ground-dt)*100))),dmg,x+dx*max(0.,dt*100-1),dx);
    };
    auto plant=[&](int k,int i,double t,double age,double arm,double life){
        if(t>=until(p,i))return;
        if(k==17)squash(i,t,t>0?0.:max(0.,-arm));
        if(k==4)armed[i]=t+arm;
        if(k==4)mine(i,t,t+arm,life);
        if(k==2)push(t+max(.01,1.-age),BLAST,i,-1);
        if(k==32||k==39){
            double wait=age==0?p.newPhase:(age<1.465?1.465-age:1.465);
            push(t+(arm<0?-arm:wait+(k==39?.35:.31)),LAUNCH,i,k,until(p,i));
        }
    };
    for(int b=0;b<np;b++){
        auto v=plants+5*b;
        if(v[1]!=p.removed||v[0]!=p.removeType)plant(int(v[0]),int(v[1]),0,v[4],v[3],v[2]);
    }
    for(int b=0;b<p.n;b++){
        int a=p.acts[b]-1;plant(c[a/54].id,a%54,p.at[b],0,15.9,1.);
    }
    for(int b=0;b<nf;b++){
        auto f=shots+10*b;
        if(f[9]==-1800){push(f[2],LAND,int(f[0])*9,-1,f[1]);continue;}
        if(f[9]<=0)continue;
        lob(0,int(f[0])*9,40+80*f[1],f[8],f[5],f[6],f[9]);
    }
    while(!events.empty()){
        pop_heap(events.begin(),events.end());auto e=events.back();events.pop_back();
        int i=e.cell,r=i/9,k=e.target;double t=e.at;
        if(e.phase==POP){
            p.hp[k]=0;p.lethal[k]=t;
        }else if(e.phase==DECAY){
            if(live(k,t)&&low[k]&&t+1e-6>=low[k]-.00001+p.hp[k]/60.)
                hurt(k,p.hp[k],t);
        }else if(e.phase==RELEASE){
            if(!live(k,t))continue;
            p.release[k]=t;resume(k,t);walk(k,t);
        }else if(e.phase==CONTACT){
            if(!live(k,t)||busy[k])continue;
            if(!upper(i,t)&&!lower(i,t)){walk(k,t);continue;}
            if(vehicle(k)){
                p.expiry[i]=min(t,p.expiry[i]);p.potEnd[i]=min(t,p.potEnd[i]);
                walk(k,t);
            }else if(z[k].k==31){
                freeze(k,t);push(t+1.,SMASH,i,k);
            }else{
                refresh(i,t);++count[i];biting[k]=i;freeze(k,t);schedule(i,t);
                // StartEating can trigger a mine to the left of a new bait
                // immediately, ahead of its previously scheduled walking contact.
                for(int m=r*9;m<r*9+9;m++)if(type[m]==4&&upper(m,t)){
                    double x=left(k,t);
                    if(x<=xy[2*m]+45.&&x+z[k].w>=xy[2*m]-70.)
                        push(t+.01,MINE,m,k,armed[m],health[m]/300.);
                }
            }
        }else if(e.phase==SMASH){
            if(!live(k,t))continue;
            if(upper(i,t)||lower(i,t)){
                p.expiry[i]=min(t,p.expiry[i]);p.potEnd[i]=min(t,p.potEnd[i]);
            }
            resume(k,t);trigger(k,t);walk(k,t);
        }else if(e.phase==CHEW){
            if(k!=generation[i]||!count[i])continue;
            refresh(i,t);
            if(chewEnd[i]&&health[i]<1.e-5){health[i]=0;p.expiry[i]=min(p.expiry[i],t);}
            if(!chewEnd[i]&&pot[i]<1.e-5){pot[i]=0;p.potEnd[i]=min(p.potEnd[i],t);}
            if(upper(i,t)||lower(i,t)){schedule(i,t);continue;}
            count[i]=0;
            for(int j=0;j<nz;j++)if(biting[j]==i){resume(j,t);walk(j,t);}
        }else if(e.phase==GLIDE){
            // Actual landing rectangle, not the centre of the original aim.
            // Projectiles remain in flight if the original target dies.
            bool melon=e.arg==80;
            double lo=e.extra+(melon?20.:0.),hi=e.extra+(melon?80.:40.);
            double best=1e9;int direct=-1,targets[N],n=0;
            for(int j=0;j<nz;j++){
                if(!live(j,t)||abs(z[j].r-r)>(melon?1:0))continue;
                double x=left(j,t);if(x>hi||x+z[j].w<lo)continue;
                targets[n++]=j;
                double pos=80*(z[j].x-z[j].speed*spent(j,t));
                if(z[j].r==r&&pos<best){best=pos;direct=j;}
            }
            if(direct<0&&k>0){
                // Jump ahead to the first possible horizontal intersection.
                int step=k;
                for(int j=0;j<nz;j++)if(z[j].r==r&&live(j,t)){
                    double dx=left(j,t)-hi;
                    if(dx>0)step=min(step,max(1,int(floor(dx/max(.001,e.dx+.8*z[j].speed)))));
                }
                push(t+.01*step,GLIDE,i,k-step,e.arg,e.extra+step*e.dx,e.dx);continue;
            }
            if(direct>=0)hurt(direct,e.arg,t);
            if(melon){
                int count=n-(direct>=0);
                double splash=count*26<=560?26:max(1,80*560/(count*26*3));
                for(int m=0;m<n;m++)if(targets[m]!=direct)hurt(targets[m],splash,t);
            }
        }else if(e.phase==LAUNCH){
            if(t>e.arg||t>55||t>=until(p,i))continue;
            int target=-1;double best=1e8,expire=e.arg;
            for(int j=0;j<nz;j++)if(z[j].r==r&&live(j,t)){
                const auto&a=z[j];double x=left(j,t);
                if(z[j].x-z[j].speed*spent(j,t)<i%9-.25)continue;
                if(x<best){target=j;best=x;}
            }
            if(t>=p.expiry[i]||t>=p.potEnd[i])continue;
            if(target<0){push(t+2.93,LAUNCH,i,k,expire);continue;}
            auto&a=z[target];double originY=xy[2*i+1]-45-(k==39?46:12);
            double launchY=a.Y+slope(80*a.x+20.-80*a.speed*spent(target,t))-slope(80*a.x+20.);
            double origin=xy[2*i]-40+(k==39?25:5);
            double aim=best+floor(.5*a.w)-(stopped(target,t)?0:40*rawVelocity[target]);
            lob(t,i,origin,max(40.,aim-origin-30)/120.,0,(launchY-originY)/120.-7.,k==39?80.:40.);
            push(t+2.93,LAUNCH,i,k,expire);
        }else if(e.phase==LOCK||e.phase==LEAP){
            if(t>=until(p,i))continue;
            double best=-1e9;int target=-1;
            for(int j=0;j<nz;j++){
                auto&a=z[j];if(a.r!=r||!live(j,t)||a.sled||a.flying||a.jump)continue;
                double x=left(j,t),lo=xy[2*i]-20,hi=xy[2*i]+25;
                double overlap=min(hi,x+a.w)-max(lo,x);
                if(x+a.w<lo||overlap<-(a.eating&&stopped(j,t)?110.:70.)-1e-6)continue;
                if(k==j){target=j;break;}
                if(overlap>best){best=overlap;target=j;}
            }
            if(e.phase==LOCK){
                if(target<0){squash(i,t+.01,0);continue;}
                if(count[i])refresh(i,t);
                locked[i]=true;
                if(count[i])schedule(i,t);
                auto&a=z[target];
                push(t+max(.01,1.25-min(1.24,e.arg)),LEAP,i,target,left(target,t)+a.w/2);
            }else{
                double aim=e.arg;
                if(target>=0)aim=left(target,t)+z[target].w/2-(stopped(target,t)?0:24*z[target].speed);
                consume(i,t);push(t+.55,LAND,i,target,aim);
            }
        }else if(e.phase==LAND){
            // Plant::DoSquashDamage uses actual overlap, not distance at lock.
            for(int j=0;j<nz;j++)if(z[j].r==r&&live(j,t)){
                double x=left(j,t);
                if(min(e.arg+25,x+z[j].w)>max(e.arg-20,x))hurt(j,1800,t);
            }
        }else if(e.phase==MINE){
            if(!upper(i,t)||t>=p.potEnd[i])continue;
            if(!live(k,t)){mine(i,t,e.arg,e.extra);continue;}
            if(left(k,t)+z[k].w<xy[2*i]-(biting[k]>=0?70.:40.)){mine(i,t+.01,e.arg,e.extra);continue;}
            if(left(k,t)>xy[2*i]+(z[k].crush()?0.:mineEdge(k))+.01){mine(i,t+.01,e.arg,e.extra);continue;}
            double life=z[k].crush()?0:3*e.extra;
            double det=max(t,e.arg);
            if(det>t+life||det>until(p,i)+.001)continue;
            if(!live(k,det))continue;
            if(det>t+.0001){push(det,MINE,i,k,det,e.extra);continue;}
            consume(i,t);
            for(int j=0;j<nz;j++)if(z[j].r==r&&live(j,t)&&
                circle(j,i,spent(j,t),60,-20))hurt(j,1800,t);
        }else if(e.phase==BLAST&&t<=until(p,i)){
            consume(i,t);
            for(int j=0;j<nz;j++)if(abs(z[j].r-r)<=1&&live(j,t)&&circle(j,i,spent(j,t),115))hurt(j,1800,t);
        }
    }
    for(int j=0;j<nz;j++) if(p.hp[j]>0&&!busy[j])p.hold[j]+=rest[j];
    // Destruction of persistent plants, at the same units as the air pass.
    // Mine, cherry and squash actions are consumed; they are not durable assets.
    for(int i=0;i<45;i++){
        if((pots&bit(i))&&p.potEnd[i]<=60)p.damage+=max(0.,.25-paid[i][0]);
        int k=type[i];
        if((k==1||k==32||k==37||k==39)&&until(p,i)<=60){
            double cost=k==1?.5:k==39?3.:1.;
            p.damage+=max(0.,cost-paid[i][1]);
        }
    }
    // Keep only the visible-foe clock; the holder of an already launched
    // projectile is immaterial. No future spawn or native random draws.
}
void timeline(Path& p)const{
    pass(p,nullptr,nullptr);
    bool repeat=false;
    for(int j=0;j<nz;j++)if(p.lethal[j]>0&&((z[j].k==30&&rounds[j]>0)||z[j].k==28))repeat=true;
    if(threat)for(int i=0;i<45;i++)if(p.expiry[i]<60&&(cover[i]&threat))repeat=true;
    if(!repeat)return;
    double deaths[N],loss[54];
    copy_n(p.lethal,nz,deaths);copy_n(p.expiry,54,loss);
    pass(p,deaths,loss);
}

 bool available(const Path&p,int k,int i)const{
    if(p.used&bit(i))return false;
    int id=c[k].id;
    if(p.pads&bit(i))return id!=16&&id!=33&&id!=19&&!(id==4&&nr==6&&(i/9==2||i/9==3));
    return p.removed==i?bool(p.mask&(1<<k)):bool(c[k].sites&bit(i));
 }
 bool place(Path&p,Job job,bool now=false)const{
    int k=job.k,i=job.i,id=c[k].id;
    if(p.n==D||!available(p,k,i))return false;
    double cost=p.spend+c[k].cost;
    int idx=int(2*snap(max(p.time,p.cd[k])));
    if(now&&(idx||cost>bank))return false;
    while(idx<=60&&max(bank,funds[idx]+income(p,idx*.5))<cost)++idx;
    double t=idx*.5;
    if(idx>60||(now&&idx)||(!now&&t>=until(p,i)))return false;
    if(!now&&((p.exposed|p.pads)&bit(i))&&t>=lossAt(p,i))return false;
    // Do not plan on a new shooter or base surviving an arriving crush.
    if(!now&&(((id==16||id==33)&&until(p,i)<=t+.5)||((id==32||id==39||id==18)&&until(p,i)<t+1.2)))return false;
    p.spend=cost;p.cd[k]=t+c[k].reload;p.time=t+.5;
    p.acts[p.n]=1+k*54+i;p.at[p.n++]=t;
    if(id==16||id==33)p.pads|=bit(i);else p.used|=bit(i);
    if(id==16||id==33)p.exposed|=bit(i);
    if(aerial||id==33||id==1||id==37||id==32||id==39||id==4||id==17||id==2)timeline(p);
    return true;
 }
 bool add(Path&p,Job job)const{
    int i=job.i;
    if(!available(p,job.k,i)){
        if((p.used|p.pads)&bit(i))return false;
        int prep=nr==6?16:33;
        int k=0;while(k<nc&&c[k].id!=prep)k++;
        if(k>=nc||!place(p,{k,i}))return false;
    }
    return place(p,job);
 }
 // Initial fire clock is uniformly drawn in PlantInitialize. Average three
 // equal-probability strata for the actual purchase, never inspect that draw.
 void purchase(const Path& path,int i,Risk& v,double& life)const{
    if(!nz||!path.n)return;
    int id=c[(path.acts[path.n-1]-1)/54].id;
    if(id!=32&&id!=39)return;
    double cap=min(20.,life);
    for(double phase:{.5,2.5}){
        Path q=path;q.newPhase=phase;timeline(q);
        auto a=risk(q,false);cap+=min(20.,until(q,i));
        v.expected+=(a.left-v.left)/3.;
        v.mass+=a.mass;v.urgent+=a.urgent;v.assets+=a.assets;
    }
    life=cap/3.;v.mass/=3.;v.urgent/=3.;v.assets/=3.;
 }
 static double score(const Risk&r){return r.left+r.expected+2*r.urgent+.04*r.mass+.25*r.assets;}
 static bool better(const Node&a,const Node&b){
    double ta=min(30.,a.v.breach),tb=min(30.,b.v.breach);
    if(ta!=tb)return ta>tb;
    double sa=score(a.v),sb=score(b.v);
    if(sa!=sb)return sa<sb;
    if(a.p.spend!=b.p.spend)return a.p.spend<b.p.spend;
    return a.p.time<b.p.time;
 }
 // Search a fresh shortlist per root, including a cell released by a shovel.
 vector<Job> options(const Path&root)const{
    vector<Job> jobs;
    for(int k=0;k<nc;k++){
        int id=c[k].id;
        if(id==1||id==16||id==33)continue;
        for(int r=0;r<nr;r++){
            bool any=id==37?bool(threat):false;
            if(id!=37)for(int j=0;j<nz;j++)if(root.hp[j]>0&&abs(z[j].r-r)<=(id==18||id==2?1:0))any=true;
            if(!any)continue;
            for(int i=9*r;i<9*r+9;i++){
                if(id==37&&!(cover[i]&threat))continue;
                if(available(root,k,i)||((water|roof|root.pads)&bit(i)))jobs.push_back({k,i});
            }
        }
    }
    return jobs;
 }
 vector<Job> shortlist(const Path&root)const{
    vector<Job> out;auto all=options(root);Node initial{root,risk(root)};
    if(!initial.v.left&&!initial.v.assets)return out;
    bool seen[8][54]{};
    vector<Node> beam{initial};
    for(int d=0;d<3&&!beam.empty();d++){
        vector<Node> next;
        for(auto&n:beam){
            Node best[8][6];bool ok[8][6]{};
            for(auto j:all){
                Node u=n;if(!add(u.p,j))continue;u.v=risk(u.p);
                if(!better(u,n))continue;
                int r=j.i/9;
                if(!ok[j.k][r]||better(u,best[j.k][r])){
                    ok[j.k][r]=true;best[j.k][r]=u;
                }
            }
            for(int k=0;k<nc;k++)for(int r=0;r<nr;r++)if(ok[k][r]){
                auto&u=best[k][r];next.push_back(u);
                int i=(u.p.acts[u.p.n-1]-1)%54;
                if(!seen[k][i]){out.push_back({k,i});seen[k][i]=true;}
            }
        }
        stable_sort(next.begin(),next.end(),better);beam.clear();
        for(auto&n:next){
            if(!n.v.left&&!n.v.assets)continue;
            if(beam.empty()||beam.front().p.acts[0]!=n.p.acts[0])beam.push_back(n);
            if(beam.size()==2)break;
        }
    }
    return out;
 }
 Node complete(const Path&p,const vector<Job>&jobs)const{
    Node best{p,risk(p)};
    if(!best.v.left&&!best.v.assets)return best;
    Node beam[2]={best,best};int size=1;
    for(int d=0;d<D&&size;d++){
        Node next[2];int count=0;
        for(int i=0;i<size;i++){
            auto consider=[&](Job j){
                Node u=beam[i];if(!add(u.p,j))return;
                u.v=risk(u.p);
                if(!better(u,beam[i]))return;
                if(better(u,best))best=u;
                if(!u.v.left&&!u.v.assets)return;
                if(!count||better(u,next[0])){
                    if(count)next[1]=next[0];
                    next[0]=u;count=min(2,count+1);
                }else if(count==1||better(u,next[1])){next[1]=u;count=2;}
            };
            for(auto j:jobs)consider(j);
            if(p.removed>=0&&!(beam[i].p.used&bit(p.removed)))
                for(int k=0;k<nc;k++)consider({k,p.removed});
            if(p.n&&p.pads){
                int pos=(p.acts[0]-1)%54;
                if(!(beam[i].p.used&bit(pos)))for(int k=0;k<nc;k++)consider({k,pos});
            }
        }
        size=count;for(int i=0;i<count;i++)beam[i]=next[i];
    }
    return best;
 }
#include "generated_rolling.hpp"
 void run(const double*b,const uint64_t*masks,const double*ps,int nplant,const double*foes,int nfoe,const int*acts,int na,double*out){
    nr=int(b[0]);nc=int(b[1]);bank=b[2];np=nplant;plants=ps;nf=int(b[3]);
    xy=b+4+4*nc;
    auto shovel=xy+18*nr;shots=shovel+108;
    Path empty{};
    for(int k=0;k<nc;k++){
        auto d=b+4+4*k;c[k]={int(d[0]),int(d[1]),d[2],d[3],masks[k]};empty.cd[k]=d[2];
        if(c[k].id==16)water=masks[k];if(c[k].id==33)roof=masks[k];
    }
    for(int i=0;i<54;i++){
        deadline[i]=raid[i]=1000;cut[i]=int(shovel[2*i]);after[i]=int(shovel[2*i+1]);
        for(int v=0;v<54;v++)if(abs(i/9-v/9)<=1&&abs(i%9-v%9)<=1)cover[i]|=bit(v);
    }
    for(int i=0;i<np;i++){
        int id=ps[i*5],pos=ps[i*5+1];asset[pos]+=id==33||id==16?.25:1.;
    }
    auto clocks=shots+nf*10+1;
    for(int j=0;j<nfoe;j++){
        auto a=foes+j*34,g=a+8;int kind=int(a[0]),row=int(a[1]);
        if(g[19]||g[10])continue;
        if(kind==28){
            int col=int(g[23]);if(col>=0&&col<9){
                int i=row*9+col;threat|=bit(i);dropping|=bit(i);
                dive[i]=clocks[2*j];aerial=true;
                // Only an observed, hittable thief can be targeted.
                if(g[8]){
                    dive[i]=min(-.001,dive[i]);thief[i]=nz+1;landing[nz]=i;
                    z[nz]={28,row,a[2],.001,a[3],-100,g[0],g[1],g[2],g[3]};
                    empty.hp[nz]=a[3];nz++;
                }
            }
            continue;
        }
        bool car=kind==30||kind==20;
        double speed=g[7]>.035?g[7]:max(.06,a[5]*.55);
        if(car)speed=max(speed,a[5]);
        // 3 px/tick is flight, not the imp's walking speed after landing.
        bool tossed=kind==32&&a[5]>2.;
        if(tossed)speed=.35;
        // Zombie::CanLoseBodyParts and UpdateDamageStates: machines, giants and
        // sleds do not lose their head at the ordinary one-third threshold.
        bool losesHead=!car&&kind!=31&&kind!=33&&kind!=40&&!g[9]&&!g[17];
        // 5-9's two launchers bypass shields (cabbage) or hit both
        // layers with the same damage (melon). A helmet still absorbs it.
        double hp=(losesHead?max(1.,a[3]-floor(g[13]/3.)+1):a[3])+(kind==29?0.:a[4]);
        if(kind==23&&clocks[2*j]>0){
            aerial=true;
            double x=a[2]*80.+40.,y=g[1]+60.;
            for(int i=0;i<45;i++){
                double dx=max(0.,abs(x-xy[2*i])-30.);
                double dy=max(0.,abs(y-xy[2*i+1])-40.);
                if(dx*dx+dy*dy<=90.*90.){
                    blast[i]=true;deadline[i]=min(deadline[i],clocks[2*j]);
                }
            }
        }
        bool pogo=kind==26&&g[16];
        z[nz]={kind,row,a[2],speed,hp,g[4],g[0],g[1],g[2],g[3],bool(g[12]),bool(g[9]),
          bool(g[5]||g[6]||g[11]||g[18]||pogo),pogo,bool(g[25]),bool(g[17]),bool(g[24]),bool(g[22]),bool(a[7])};
        empty.hp[nz]=hp;empty.hold[nz]=g[20]?1.:0.;
        if(kind==31&&g[16]&&a[2]*80.-20.>400.)throwThreshold[nz]=floor(g[13]/2.);
        if(tossed){
            double landX=min(2.75,a[2]);
            empty.hold[nz]+=max(0.,a[2]-landX)/a[5]+.65;
            z[nz].x=landX;z[nz].X-=80.*(a[2]-landX);
        }
        if(kind==30){
            rounds[nz]=int(clocks[2*j+1]);nextBall[nz]=clocks[2*j];aerial=true;
            if(rounds[nz])for(int v=row*9;v<row*9+9;v++)if(asset[v]&&a[2]>=v%9+2.)threat|=bit(v);
        }
        rawVelocity[nz]=a[5];
        if(kind==23&&clocks[2*j]>0)pop[nz]=clocks[2*j];
        if(kind==31||kind==20)aerial=true;
        nz++;
    }
    // Estimate a lower purchase envelope on the half-second grid. Natural sky income
    // and producer ages only; no access to the sampled next production tick.
    for(int n=0;n<nf;n++){
        auto ball=shots+n*10;
        if(ball[9]>=0||ball[7]<=0)continue;
        double t=flightTime(40+80*ball[1],ball[8],ball[5],ball[6],60);
        int cell=int(ball[0])*9+clamp(int(ball[1]+ball[8]*1.25*t),0,8);
        aerial=true;if(asset[cell])threat|=bit(cell);
    }
    aerial=true; // ordinary chewing also changes shooter lifetime
    attacks(empty);
    initial=empty;
    double budget[61];budget[0]=bank;
    for(int step=1;step<=60;step++){
        double t=step*.5,expected=max(0.,t-.5)/b[4+4*nc+18*nr+108+nf*10];
        double variance=.24;
        for(int i=0;i<np;i++)if(int(ps[i*5])==1){
            int pos=ps[i*5+1];double a=ps[i*5+4],dt=min(t,until(empty,pos));
            auto events=[](double age){
                if(age<=3)return 0.;
                if(age<12.5)return (age-3.)/9.5;
                if(age<26.5)return 1.;
                return 1.+(age-26.5)/24.25;
            };
            double gain=max(0.,events(a+max(0.,dt-.5))-events(a));

            expected+=gain;variance+=gain*(1.-min(1.,gain));
        }
        budget[step]=max(budget[step-1],bank+25*floor(max(0.,expected-.8*sqrt(variance))));
    }
    funds=budget;
    for(int cost=0,i=0;cost<=1000;cost++){
        while(i<=60&&funds[i]<cost)i++;
        first[cost]=i;
    }
    initSupports(empty,ps,np);
    auto existing=[&](int cell,int remove){
        Path p=empty;p.exposed=present&~topped;
        if(cell>=0&&(present&bit(cell))){
            if(remove==16||remove==33)p.exposed&=~bit(cell);
            else p.exposed|=bit(cell);
        }
        p.removed=cell;p.removeType=remove;p.mask=cell<0?0:after[cell];
        timeline(p);
        return p;
    };
    auto exportLane=[&](int key,const Path& path){
        if(!conversions)return;
        double* tail=conversions+7*54*8+key*10;
        fill_n(tail,10,0.);
        auto count=[&](int id,int i,double t){
            if(id!=32&&id!=39)return;
            double untilLost=until(path,i);
            for(int j=0;j<2;j++){
                double horizon=j?30:10;
                if(t<=horizon&&untilLost>horizon)tail[5*j+i/9]+=id==39?2.:1.;
            }
        };
        for(int b=0;b<np;b++){
            auto v=plants+5*b;
            if(v[1]!=path.removed||v[0]!=path.removeType)count(int(v[0]),int(v[1]),0.);
        }
        for(int b=0;b<path.n;b++){
            int a=path.acts[b]-1;count(c[a/54].id,a%54,path.at[b]);
        }
    };
    auto root=existing(-1,-1);Path waitPath=root;auto jobs=orders?vector<Job>{}:shortlist(root);
    for(int a=0;a<na;a++){
        int act=acts[a];Path p=root;
        if(act>=541){int i=act-541;p=existing(i,cut[i]);p.time=.5;}
        else if(act){if(!place(p,{(act-1)/54,(act-1)%54},true))throw 2;}
        else p.time=.5;
        if(trace)for(int j=0;j<nz;j++){
            double *q=trace+(a*N+j)*4;
            q[0]=z[j].k;q[1]=z[j].r;q[2]=z[j].x;q[3]=p.hp[j];
        }
        if(!act)p.time=.5; if(act<541)exportLane(act,p);
        auto v=risk(p,false);
        Node ans{p,risk(p)};

        if(orders){
            Path q=p;
            bool ok=act<541;
            for(int u=0;u<int(orders[0]) && ok;u++){
                int b=int(orders[1+2*u])-1;
                double at=orders[2+2*u];
                if(b<0||b>=54*nc||at<q.time||at>30){ok=false;break;}
                q.time=at;
                if(!place(q,{b/54,b%54})||q.at[q.n-1]!=at||q.spend>bank)ok=false;
            }
            if(ok)ans=Node{q,risk(q)};
        }else if(act<541) ans=complete(p,jobs);
        else {
            // A shovel takes a whole decision. Force exactly one paid and legal
            // replacement before the beam can do anything on any other tile.
            // If none exists, expose an empty path, not an unrelated rescue.
            bool found=false;
            for(int k=0;k<nc;k++){
                if(c[k].id==p.removeType||c[k].id==33||c[k].id==1)continue;
                if(c[k].cost>bank||c[k].cool>.5)continue;
                Path pair=p;
                if(!place(pair,{k,p.removed})||pair.at[0]!=.5)continue;

                Node tail{pair,risk(pair,false)};
                if(conversions && p.removeType!=33){
                    double *v=conversions+(8*p.removed+k)*6;
                    auto val=tail.v;double life=until(pair,p.removed);
                    purchase(pair,p.removed,val,life);
                    v[0]=1;v[1]=score(val);v[2]=val.left+val.expected;
                    v[3]=val.urgent;v[4]=val.assets;v[5]=life;
                    // pair carries the exact cost, cooldown, used tile and half-second.
                    // Use the same 5-placement beam as for wait and direct spending.
                    exportLane(541+8*p.removed+k,pair);
                    // This candidate actually executes only the paid pair.
                    recordPlan(541+8*p.removed+k,0,act,pair);
                    auto future=tail;
                    conversions[8*54*6+8*p.removed+k]=score(future.v);
                    auto *record=conversions+7*54*8+(541+8*54)*10+(8*p.removed+k)*12;
                    record[0]=val.rows; record[1]=val.mass;
                    record[2]=future.v.left;record[3]=future.v.rows;record[4]=future.v.mass;
                    record[5]=future.p.spend;record[6]=max(0.,future.p.spend-bank);
                    record[7]=future.p.n;record[8]=future.v.urgent;record[9]=future.v.assets;
                    record[10]=future.p.at[0];record[11]=future.p.acts[0];
                }
                if(!found || better(tail,ans)){
                    found=true;ans=tail;
                }
            }
        }
        if(act<541){
            recordPlan(act,0,act,p);
            recordPlan(act,1,act,ans.p);
            // Preserve the already chosen absolute future deployments. A
            // legal purchase now is a candidate only if the entire retained
            // suffix remains feasible under its updated resources and layers.
            if(carry&&int(carry[0])==0&&act>0){
                Path amended=p;int n=int(carry[1]);
                // A newly affordable first promised plant may be deployed
                // earlier. All other promised deployments retain their times.
                int start=n>0&&act==int(carry[2])?1:0;
                bool ok=n>0&&n-start+p.n<=D;
                for(int j=start;j<n&&ok;j++){
                    int b=int(carry[2+j*2])-1;double at=carry[3+j*2];
                    if(b<0||b>=54*nc||at<amended.time||at>30){ok=false;break;}
                    amended.time=at;
                    if(!place(amended,{b/54,b%54})||amended.at[amended.n-1]!=at)ok=false;
                }
                if(ok)recordPlan(act,3,act,amended);
            }
            if(act==0)investmentAlternatives(p,jobs);
            else if(c[(act-1)/54].id==33){
                // A currently legal support purchase may fund a producer on
                // this exact tile. This is an option, not a compulsory follow-up.
                for(int k=0;k<nc;k++)if(c[k].id==1){
                    Path economic=p;
                    if(place(economic,{k,(act-1)%54}))recordPlan(act,2,act,economic);
                }
            }
        }
        if(act==0){waitPath=ans.p;for(int j=0;j<ans.p.n;j++)if(ans.p.at[j]<.5)throw 4;}
        auto y=out+38*a;
        if(carry&&act==int(carry[0])&&act<541){
            Path q=p;int n=int(carry[1]);bool ok=n>=0&&n+p.n<=D;
            for(int j=0;j<n&&ok;j++){
                int b=int(carry[2+j*2])-1;double at=carry[3+j*2];
                if(b<0||b>=54*nc||at<q.time||at>30){ok=false;break;}
                q.time=at;
                if(!place(q,{b/54,b%54})||q.at[q.n-1]!=at)ok=false;
            }
            if(ok){
                auto r=risk(q);recordPlan(CARRY_KEY,0,act,q);carry[12]=1;auto v=carry+13;
                v[3]=r.left;v[4]=r.rows;v[5]=r.mass;v[6]=q.spend;
                v[7]=max(0.,q.spend-bank);v[8]=q.n;
                for(int j=0;j<q.n;j++){v[10+2*j]=q.acts[j];v[11+2*j]=q.at[j];}
                v[21]=r.urgent;v[23]=r.assets;v[25]=score(r);
            }
        }
// Export only an executable same-square continuation and the realized benefit
// of delaying a visible attacker. All actions remain available to the scorer.
if(act>0&&act<=nc*54&&(p.pads&bit((act-1)%54))){
    int i=(act-1)%54;
    const auto&w=open[i];
    const double loss=until(p,i);
    double coverAt=loss;
    for(int u=1;u<ans.p.n;u++){
        int b=ans.p.acts[u]-1;
        if(b%54!=i||c[b/54].id==33)continue;
        // place() has already charged the whole prefix, operation slots and cooldowns.
        if(ans.p.at[u]<loss){
            y[30+b/54]=ans.p.at[u];
            coverAt=ans.p.at[u];
        }
        break;
    }
    double stop=min(coverAt,loss);
    double dt=max(0.,min(w.delay,stop-w.arrival));
    bool helps=false;
    if(dt>0){
        // Earlier launch/hit, a mine arming, or time for a real scheduled rescue.
        // Neither the urgency discount alone nor a different lane's win counts.
        double saved=0,planned=0;
        for(int j=0;j<nz;j++)if(z[j].r==i/9){
            saved+=max(0.,root.hp[j])-max(0.,p.hp[j]);
            planned+=max(0.,waitPath.hp[j])-max(0.,ans.p.hp[j]);
        }
        helps=saved>.01;
        if(planned>.01){
            for(int u=1;u<ans.p.n;u++){
                int b=ans.p.acts[u]-1,id=c[b/54].id;
                if(id==33||id==1||id==37)continue;
                if(abs((b%54)/9-i/9)>(id==2||id==39?1:0))continue;
                double at=ans.p.at[u];
                if(at>w.arrival&&at<=stop&&c[b/54].cool>w.arrival)helps=true;
            }
        }
    }
    y[26]=w.arrival;y[27]=helps?dt:0.;y[28]=loss;
}

        y[0]=v.left;y[1]=v.rows;y[2]=v.mass;y[3]=ans.v.left;y[4]=ans.v.rows;y[5]=ans.v.mass;
        y[6]=ans.p.spend;y[7]=max(0.,ans.p.spend-bank);y[8]=ans.p.n;y[9]=score(v);
        for(int i=0;i<ans.p.n;i++){y[10+i*2]=ans.p.acts[i];y[11+i*2]=ans.p.at[i];}
        y[20]=v.urgent;y[21]=ans.v.urgent;y[22]=v.assets;y[23]=ans.v.assets;
        y[24]=act>0&&act<=nc*54?until(p,(act-1)%54):1000;
        if(act>0&&act<=nc*54){
            purchase(p,(act-1)%54,v,y[24]);
            y[0]=v.left+v.expected;y[2]=v.mass;y[9]=score(v);y[20]=v.urgent;y[22]=v.assets;
        }
        // The live contact queue has already resolved interruptions and layer loss.
        y[25]=score(ans.v);
    }
 }
};
}
extern "C" __declspec(dllexport) int solve_layers(const double*b,const uint64_t*m,const double*p,int np,const double*z,int nf,const int*a,int na,double*y,double*conversions,double*io,double*records){
 if(b[0]!=5||nf>N||b[0]<5||b[0]>6||b[1]!=8||na<1||a[0]!=0)return 1;
 try{Solver s{};s.conversions=conversions;s.carry=io;s.planRecords=records;s.run(b,m,p,np,z,nf,a,na,y);return 0;}catch(...){return 2;}
}
extern "C" __declspec(dllexport) int reserved_roof4(const double*b,const uint64_t*m,const double*p,int np,const double*z,int nf,const int*a,int na,double*y,double*trace){
 if(b[0]!=5||nf>N||b[0]<5||b[0]>6||b[1]!=8||na<1||a[0]!=0)return 1;
 try{Solver s{};s.orders=trace;s.run(b,m,p,np,z,nf,a,na,y);return 0;}catch(...){return 2;}
}
