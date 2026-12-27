// Night deck [9,13,15,11,14,8,17,2,20,31]. Only observed traffic,
// visible tombstones and current plants are used. There is no wave roster.
namespace nightsurge20 {
constexpr int cells=45;
enum Card { Sun,Shy,Doom,Grave,Ice,Puff,Squash,Cherry,Pepper,Magnet };
struct Memory {
    int tick=-1;
    std::array<int,cells> kind{},age{};
    std::array<double,cells> reload{};
    std::array<double,5> traffic{},metal{};
};
Memory memory;
void reset(){memory=Memory{};}

struct Slot {
    bool grave=false,busy=false,hidden=false;
    int kind=-1;
    double hp=0.,x=0.,y=0.,spent=0.,fear=1e6;
};
struct Lane {
    int last=-1,front=-1,farm=0,puffs=0,shooters=0,graves=0;
    double mouths=0.,crowd=0.;
};
struct Enemy : TVThreat {
    bool chews=false,spore=false,smash=false,football=false;
    double speedRisk=0.,stop=0.,freeze=1e6,home=0.,front=0.,mass=0.,bulk=0.;
    double armor=0.,claimed=1e6;
    int order=0;
    double travel(double dt) const {
        return v*std::max(0.,dt-stop-std::clamp(dt-freeze,0.,5.));
    }
    double eta(double dx) const {
        const double arrive=stop+std::max(0.,dx)/v;
        return arrive+(arrive>freeze?5.:0.);
    }
};
// Plant::UpdateScaredyShroom tests a 120 px circle about (mX,mY+20).
// A walker one row away may suppress this plant before its own target arrives.
double cower(const std::vector<Enemy>& foes,int row,double x,double y){
    double first=1e6;
    for(const auto& z:foes){
        if(std::abs(row-z.r)>1)continue;
        const double dy=y+20.-std::clamp(y+20.,z.top,z.bottom);
        if(std::abs(dy)>120.)continue;
        const double half=std::sqrt(std::max(0.,120.*120.-dy*dy));
        if(z.right<x-half)continue;
        if(z.left<=x+half)return 0.;
        first=std::min(first,z.eta((z.left-x-half)/80.));
    }
    return first;
}
// One projectile consumes one part of a shooter's time budget. A scared
// mushroom has long range but a finite firing window and projectile flight.
double shots(const Enemy& z,double sx,double delay,double need,double& spent,
             bool shy,double fear){
    const double dx=z.x-sx;
    if(dx<=.02||need<=0.||(shy?!z.ground:!z.spore))return 0.;
    const double enter=shy||dx<=3.32?0.:z.eta(dx-3.32);
    const double first=std::max({spent,delay,enter});
    const double last=std::min(fear,z.eta(dx-.02));
    const double windup=shy?.70+std::min(1.6,dx/4.1):.48;
    const double damage=std::min(need,std::max(0.,last-first-windup)*20./1.43);
    if(damage>0.)spent=first+damage*1.43/20.;
    return damage;
}
struct Pull { int id=-1; double time=1e6,rank=1e6; };
// Select a single piece of metal. The in-game range is measured from
// (mX,mY+20), but ties use top-left positions with an extra 80 px per row.
Pull attract(const std::vector<Enemy>& foes,int row,double x,double y,double wait){
    Pull p;
    for(int j=0;j<int(foes.size());++j){
        const auto& z=foes[j];
        const int rows=std::abs(row-z.r);
        if(z.armor<=0.||rows>2||z.claimed<=wait)continue;
        const double dy=y+20.-std::clamp(y+20.,z.top,z.bottom);
        const double radius=z.eating&&wait<=z.stop?320.:270.;
        if(std::abs(dy)>radius)continue;
        double edge=std::sqrt(std::max(0.,radius*radius-dy*dy));
        double at=wait,advance=z.travel(at)*80.;
        if(z.right-advance<x-edge)continue;
        if(z.left-advance>std::min(double(BOARD_WIDTH),x+edge)){
            if(std::abs(dy)>270.)continue;
            edge=std::sqrt(std::max(0.,270.*270.-dy*dy));
            at=z.eta((z.left-std::min(double(BOARD_WIDTH),x+edge))/80.);
            if(at>wait+7.||at<wait)continue;
            advance=z.travel(at)*80.;
        }
        if(z.x-advance/80.<=z.limit||z.claimed<=at)continue;
        const double rank=std::hypot(x-z.left+advance,y-z.top)+rows*80.;
        if(at<p.time||(at==p.time&&(rank<p.rank||
           (rank==p.rank&&p.id>=0&&z.order<foes[p.id].order))))p={j,at,rank};
    }
    return p;
}
// Radial burns use the target rectangle at the estimated detonation time.
double burn(const Enemy& z,int r,double sx,double y,int k,double dt){
    if(std::abs(z.r-r)>(k==Doom?3:k==Cherry?1:0))return 0.;
    const double d=z.travel(dt);
    if(z.x-d<=z.limit||z.left-80.*d>WIDE_BOARD_WIDTH)return 0.;
    if(k==Pepper)return 1.;
    const double x=LAWN_XMIN+80.*(sx+d);
    const double dx=x-std::clamp(x,z.left,z.right),dy=y-std::clamp(y,z.top,z.bottom);
    const double radius=k==Doom?250.:115.;
    const double gap=radius*radius-dx*dx-dy*dy;
    return gap<0.?0.:.74+.26*clamp01(gap/(32.*radius));
}
TVScores scores(Board& b,const TVWeights& w){
    TVScores s;s.fill(-1e7);s[0]=0.;
    if(b.mMainCounter<memory.tick)reset();
    const int dt=memory.tick<0?0:b.mMainCounter-memory.tick;
    memory.tick=b.mMainCounter;
    std::array<Slot,cells> board{};
    std::array<Lane,6> lanes{};
    std::array<double,10> cd{},cost{},n{};
    std::array<bool,10> ready{};
    for(int k=0;k<10;++k){
        auto& card=b.mSeedBank->mSeedPackets[k];
        ready[k]=card.CanPickUp();
        cd[k]=CoolingTicks(card)*.01;
        cost[k]=b.GetCurrentPlantCost(card.mPacketType,card.mImitaterType);
    }
    const double sun=b.mSunMoney+b.CountSunBeingCollected();
    const double progress=double(b.mCurrentWave)/std::max(1,b.mNumWaves);
    int big=0,young=0;
    for(int i=0;i<cells;++i){
        auto& a=board[i];
        const int c=i%9,r=i/9;
        a.x=b.GridToPixelX(c,r);a.y=b.GridToPixelY(c,r);
        a.grave=b.GetGraveStoneAt(c,r)!=nullptr;
        if(a.grave)++lanes[r].graves;
    }
    for(auto p:b.mPlants){
        const int r=p->mRow,c=p->mPlantCol;
        if(r<0||r>=5||c<0||c>=9||p->mDead)continue;
        const int k=PlantKind(p->mSeedType);
        if(k<0||k>=10)continue;
        auto& a=board[9*r+c];auto& l=lanes[r];
        ++n[k];
        a.kind=k;a.hp=p->mPlantHealth;a.x=p->mX;a.y=p->mY;
        if(k==Sun){
            ++l.farm;l.last=std::max(l.last,c);
            if(p->mState==STATE_SUNSHROOM_BIG)++big;
        }
        if(k==Puff)++l.puffs;
        if(k==Shy){
            a.hidden=p->mState!=STATE_READY;
            ++l.shooters;
        }
        if(k==Shy||k==Magnet)l.front=std::max(l.front,c);
        if(k==Magnet)a.busy=p->mState==STATE_MAGNETSHROOM_CHARGING||
                            p->mState==STATE_MAGNETSHROOM_SUCKING;
    }
    double pendingIce=1e6;
    for(int i=0;i<cells;++i){
        const auto& a=board[i];
        if(a.kind!=memory.kind[i])memory.age[i]=0;
        memory.kind[i]=a.kind;
        memory.age[i]+=std::min(kStep,dt);
        memory.reload[i]=a.busy?(memory.reload[i]>0.?std::max(.01,memory.reload[i]-.01*dt):15.):0.;
        if(a.kind==Ice)pendingIce=std::max(0.,1.-memory.age[i]*.01);
        if(a.kind==Sun&&memory.age[i]<1150)++young;
    }
    for(auto& threat:memory.metal)threat*=std::exp(-dt*.00018);
    std::vector<Enemy> foes;
    for(auto z:b.mZombies){
        const int r=z->mRow;
        if(r<0||r>=5||!CanBreach(*z)||!z->EffectedByDamage(127U))continue;
        const auto rect=z->GetZombieRect();
        if(rect.mX>WIDE_BOARD_WIDTH)continue;
        const auto type=z->mZombieType;
        const auto phase=z->mZombiePhase;
        Enemy t{};
        t.order=int(foes.size());
        const double x=ZombieX(*z);
        t.r=r;t.x=x;t.limit=tvBreach(*z);t.eating=z->mIsEating;
        t.left=rect.mX;t.right=rect.mX+rect.mWidth;
        t.top=rect.mY;t.bottom=rect.mY+rect.mHeight;
        t.spore=z->EffectedByDamage(9U);t.smash=z->EffectedByDamage(13U);
        t.ground=z->EffectedByDamage(1U);
        const bool pole=phase==PHASE_POLEVAULTER_PRE_VAULT||phase==PHASE_POLEVAULTER_IN_VAULT;
        t.chews=!pole&&phase!=PHASE_RISING_FROM_GRAVE;
        double speed=std::abs(WalkMotion(*z,b.mApp->ReanimationTryToGet(z->mBodyReanimID),
                                        !z->ZombieNotWalking()).mean)*100./80.;
        if(speed<.035)speed=.48*ZombieSpeed(*z);
        t.v=std::clamp(speed,.045,.95);
        t.football=type==ZOMBIE_FOOTBALL;
        t.speedRisk=std::max(clamp01((t.v-.17)/.32),double(pole||t.football));
        t.hp=std::max(1,z->mBodyHealth-(z->CanLoseBodyParts()?z->mBodyMaxHealth/3-1:0))+
             std::max(0,z->mHelmHealth)+std::max(0,z->mShieldHealth);
        if(z->mZombieHeight==HEIGHT_ZOMBIE_NORMAL&&phase!=PHASE_RISING_FROM_GRAVE){
            if(z->mHelmType==HELMTYPE_PAIL||z->mHelmType==HELMTYPE_FOOTBALL)
                t.armor=std::max(0,z->mHelmHealth);
            else if(z->mShieldType==SHIELDTYPE_DOOR)t.armor=std::max(0,z->mShieldHealth);
        }
        if(t.armor>0.)memory.metal[r]=1.;
        t.canSlow=z->CanBeFrozen()&&!z->IsMovingAtChilledSpeed();
        if(t.eating)t.stop=1.2;
        if(z->mIceTrapCounter>0)t.stop=2.3;
        if(pendingIce<2.&&t.canSlow&&t.x-t.travel(pendingIce)>t.limit){
            t.freeze=pendingIce;t.damage+=20.;
        }
        const double back=t.football||type==ZOMBIE_POLEVAULTER?60.:0.;
        t.squashMin=x-CellX(t.right+20.+back);
        t.squashMax=x-CellX(t.left-25.-(t.eating?110.:70.));
        if(phase==PHASE_POLEVAULTER_PRE_VAULT)t.squashMax=x-CellX(t.left+20.);
        ++lanes[r].crowd;
        if(t.chews)++lanes[r].mouths;
        foes.push_back(t);
    }
    for(int r=0;r<5;++r)memory.traffic[r]=std::max(memory.traffic[r]*std::exp(-dt*.00065),
                                                   clamp01(lanes[r].crowd/3.));
    if(std::none_of(ready.begin(),ready.end(),[](bool a){return a;}))return s;
    std::sort(foes.begin(),foes.end(),[](const auto& a,const auto& b){return a.left<b.left;});
    for(int i=0;i<cells;++i)if(board[i].kind==Shy)
        board[i].fear=cower(foes,i/9,board[i].x,board[i].y);
    // Claim at most one item per existing magnet over this short horizon.
    std::array<bool,cells> used{};
    for(int pass=0;pass<int(n[Magnet]);++pass){
        Pull next;int selected=-1;
        for(int i=0;i<cells;++i)if(board[i].kind==Magnet&&!used[i]&&memory.reload[i]<=6.){
            const Pull p=attract(foes,i/9,board[i].x,board[i].y,memory.reload[i]);
            if(p.id>=0&&p.time<next.time){next=p;selected=i;}
        }
        if(selected<0||next.time>6.)break;
        used[selected]=true;
        auto& z=foes[next.id];z.claimed=next.time;
        z.hp=std::max(1.,z.hp-z.armor/(1.+next.time*.055));
    }
    double worst=0.,pressure=0.,earliest=100.,mass=0.;
    std::array<bool,cells> claimed{};
    for(auto& z:foes){
        const auto& l=lanes[z.r];
        double stall=0.;
        for(int i=0;i<cells&&z.damage<z.hp;++i){
            const auto& a=board[i];
            const int k=a.kind;
            if(k<0)continue;
            const double sx=i%9+.5,dx=z.x-sx;
            if(k==Doom||k==Cherry||k==Pepper){
                if(burn(z,i/9,sx,a.y+40.,k,std::max(0.,1.-memory.age[i]*.01))>0.)z.damage=z.hp;
            }
            if(i/9!=z.r)continue;
            if(k==Squash&&z.smash&&!claimed[i]&&dx>=z.squashMin){
                z.damage+=1800.;claimed[i]=true;
            }
            if(k==Puff&&z.chews&&dx>=-.1)stall+=.01*a.hp/std::max(1.,l.mouths*.65);
        }
        if(z.damage>=z.hp)continue;
        // Give nearby free spores the first claim. Separate time budgets
        // keep several enemies from each consuming a full firing window.
        for(int k:{Puff,Shy})for(int i=z.r*9;i<z.r*9+9;++i){
            auto& a=board[i];
            if(a.kind!=k)continue;
            const double dealt=shots(z,i%9+.5,a.hidden?.8:0.,z.hp-z.damage,a.spent,k==Shy,a.fear);
            z.damage+=std::clamp(w[k==Puff?80:83],.25,1.)*dealt;
        }
        z.remaining=clamp01((z.hp-z.damage)/std::max(80.,z.hp));
        z.mass=.08+.92*z.remaining;
        z.bulk=std::min(2.,std::max(0.,z.hp-z.damage)/600.);
        z.home=z.eta(z.x-.15)+std::min(5.,stall);
        z.front=l.last<0?z.home:z.eta(z.x-l.last-1.)+std::min(4.,stall);
        if(l.front>=0&&z.x>l.front+.2)z.front=std::min(z.front,z.eta(z.x-l.front-.95)+3.);
        const double caution=std::clamp(w[81],.45,1.6);
        const double u=1./(1.+std::pow(z.home/(9.*caution),2.));
        const double m=1./(1.+std::pow(z.front/(8.*caution),2.));
        z.risk=std::max(.01,(.06+w[84]*u+w[85]*m)*(1.+w[82]*z.speedRisk)*z.mass);
        worst=std::max(worst,z.risk);pressure+=z.risk;mass+=z.mass;
        if(z.remaining>.2)earliest=std::min(earliest,std::min(z.home,z.front+3.));
    }
    const double farms=n[Sun];
    const double income=std::max(.05,(.62*(farms-big)+1.03*big+.26*young)*std::clamp(w[86],.55,1.4));
    const double net=clamp01(income/9.),cash=clamp01(sun/350.),rush=clamp01(pressure/3.);
    const double safety=clamp01(earliest/18.);
    const double reserve=std::max(0.,w[90]*net+w[91]*clamp01(mass/4.));
    const double waitCost=std::max(.09,w[87]+w[88]*clamp01(worst)-.1*net);
    double hold=0.;int planned=-1;
    for(int i=0;i<cells;++i){
        const int r=i/9,c=i%9;
        const auto& a=board[i];
        const auto& l=lanes[r];
        const bool lift=a.kind>=0;
        if(lift&&(a.kind!=Puff||!Legal(b,kFirstShovel+i)))continue;
        if(!lift&&b.CanPlantAt(c,r,kSeeds[a.grave?Grave:Sun])!=PlantingReason::PLANTING_OK)continue;
        const double sx=c+.5,depth=c/8.;
        double danger=0.;
        for(const auto& z:foes){
            if(z.r!=r||z.mass<=0.||z.x<sx-.35)continue;
            danger=std::max(danger,z.mass/(1.+z.eta(z.x-sx-.48)/6.));
        }
        for(int k=0;k<10;++k){
            if((k==Grave)!=a.grave)continue;
            const bool free=k==Puff;
            const bool blast=k==Doom||k==Cherry||k==Pepper;
            if(free&&!ready[k])continue;
            if(lift&&(!blast||!ready[k]))continue;
            const int action=lift?kFirstShovel+i:1+54*k+i;
            const bool can=lift||(ready[k]&&Legal(b,action));
            if(!can&&ready[k])continue;
            const double price=cost[k];
            const double wait=std::max({cd[k],(price-sun)/income,lift?.5:0.});
            if(wait>35.)continue;
            double val=w[k],best=0.,urgent=0.;
            if(k==Sun){
                val+=w[10]*farms+w[11]*l.farm+w[12]*depth+w[13]*progress+w[14]*cash+
                    w[15]*danger+w[16]*clamp01(worst)+w[17]*rush+w[18]*std::max(0.,farms-11.);
            }else if(k==Grave){
                // Clear near graves and free firing positions as the economy
                // grows. No prediction of what may later emerge is needed.
                const double crowded=clamp01((l.graves+l.farm+l.puffs+l.shooters)/7.);
                const double vulnerability=(1.-depth)+.55*crowded+.35/(1.+l.shooters);
                val+=w[19]*vulnerability+w[69]*progress+w[70]*net+w[71]*danger;
            }else if(k==Puff||k==Shy){
                const bool shy=k==Shy;
                const double fear=shy?cower(foes,r,a.x,a.y):1e6;
                double spent=0.,gain=0.,timing=0.,protect=0.;
                for(const auto& z:foes){
                    if(z.r!=r||z.mass<=0.)continue;
                    const double dx=z.x-sx-z.travel(wait);
                    if(dx<-.22)continue;
                    const double need=std::max(0.,z.hp-z.damage);
                    const double raw=shots(z,sx,wait,need,spent,shy,fear);
                    const double use=clamp01(raw/std::max(80.,need));
                    gain+=raw/200.;best=std::max(best,use*z.risk);
                    timing=std::max(timing,z.remaining*clamp01(1.-std::abs(dx-2.95)/3.));
                    if(z.chews&&c>l.last)
                        protect=std::max(protect,z.risk/(1.+std::max(0.,dx)/1.6));
                }
                if(shy){
                    const double exposure=clamp01(1.-(fear-wait)/9.);
                    val+=w[64]*std::min(2.,gain)+w[65]*best+w[66]*l.shooters+
                        w[67]*(exposure+.5*danger)+w[68]*depth+w[56]*memory.traffic[r];
                }else{
                    val+=w[50]*std::min(2.,gain)+w[51]*best+w[52]*timing+w[53]*protect+
                        w[54]*l.puffs+w[55]*std::abs(depth-.58)+w[56]*memory.traffic[r];
                }
            }else if(k==Magnet){
                const Pull pick=attract(foes,r,a.x,a.y,wait);
                double future=0.,overlap=0.;
                for(int row=0;row<5;++row)if(std::abs(row-r)<=2)
                    future+=memory.metal[row]/(1.+.55*std::abs(row-r));
                for(const auto& m:board)if(m.kind==Magnet)
                    overlap+=clamp01(1.-std::hypot(m.x-a.x,m.y-a.y)/315.);
                double removal=0.;
                if(pick.id>=0){
                    const auto& z=foes[pick.id];
                    // Taking a helmet does not stop the football player.
                    // Credit the strip only when fire can finish the body.
                    const auto& target=lanes[z.r];
                    const double cover=.44+.56*clamp01(.58*target.shooters+.46*target.puffs);
                    const double share=clamp01(z.armor/std::max(100.,z.hp));
                    removal=std::min(1.4,z.armor/850.)*cover/(1.+(pick.time-wait)/6.);
                    best=share*cover*z.risk/(1.+(pick.time-wait)/3.);
                }
                val+=w[92]*removal+w[93]*(future-.8*overlap)+w[94]*best+
                    w[15]*danger+w[66]*n[Magnet]*.35;
            }else if(k==Ice){
                if(pendingIce<2.)continue;
                double cold=0.,fast=0.;
                for(const auto& z:foes){
                    if(!z.canSlow||z.mass<=0.||z.x-z.travel(wait+1.)<=z.limit)continue;
                    cold+=z.mass;urgent+=z.risk;
                    best=std::max(best,z.risk);fast+=z.speedRisk*z.mass;
                }
                if(cold<=0.)continue;
                const double reload=clamp01((std::min({cd[Doom],cd[Cherry],cd[Pepper]})-wait)/12.);
                val+=w[72]*std::min(10.,cold)+w[73]*std::min(5.,urgent)+w[74]*best+
                    w[75]*std::min(3.,fast)+w[76]*reload+w[77]*net+
                    w[78]*clamp01((cd[Doom]-wait)/8.)+w[79]*danger;
            }else if(k==Squash){
                double contact=0.,gain=0.,bulk=0.,extra=0.,fast=0.,x0=0.;
                bool locked=false;
                for(const auto& z:foes){
                    if(z.r!=r||!z.smash||z.mass<=0.)continue;
                    const double dx=z.x-sx-z.travel(wait);
                    if(dx<z.squashMin)continue;
                    if(!locked){x0=dx;locked=true;}
                    else if(std::abs(dx-x0)>.68)continue;
                    const double gap=std::max(0.,dx-z.squashMax);
                    const double effect=1./(1.+gap*.23/z.v);
                    best=std::max(best,effect*z.risk);
                    fast=std::max(fast,effect*z.speedRisk*z.mass);
                    contact=std::max(contact,z.mass*clamp01(1.-std::abs(dx-.60)*.55));
                    gain=std::max(gain,effect*z.mass);bulk+=effect*z.bulk;
                    extra+=effect*z.mass;
                }
                if(gain<=0.)continue;
                val+=w[57]*gain+w[58]*best+w[59]*contact+w[60]*std::min(2.,bulk)+
                    w[61]*std::min(2.,extra-gain)+w[62]*fast+w[63]*net;
            }else{
                // Offer one short deferment when a moving cluster will
                // enter the circle. This is a prediction from visible motion,
                // not a simulated step or a look at the next spawn.
                const int j=k==Doom?20:k==Cherry?30:40;
                double firstValue=-1e7,laterValue=-1e7;
                const int options=(k!=Pepper&&!lift&&wait<1.&&safety>.14)?2:1;
                for(int option=0;option<options;++option){
                    const double delay=option?1.5:0.;
                    const double fuse=wait+1.+delay;
                    double hits=0.,bulk=0.,rows=0.,fast=0.,peak=0.,risk=0.;
                    std::array<double,5> covered{};
                    for(const auto& z:foes){
                        if(z.mass<=0.)continue;
                        const double effect=burn(z,r,sx,a.y+40.,k,fuse);
                        if(effect<=0.)continue;
                        const double value=effect*z.mass;
                        peak=std::max(peak,effect*z.risk);
                        covered[z.r]=std::max(covered[z.r],value);
                        hits+=value;risk+=effect*z.risk;bulk+=effect*z.bulk;
                        fast+=value*z.speedRisk;
                    }
                    if(hits<=0.)continue;
                    for(double nRow:covered)rows+=nRow;
                    const double premature=safety*clamp01(1.-peak);
                    const double next=k==Doom?std::min(cd[Cherry],cd[Pepper]):
                        std::min(cd[Doom],cd[k==Cherry?Pepper:Cherry]);
                    const double context=clamp01((next-wait-delay)/24.)*
                        (1.-clamp01(peak/1.65))*(1.-clamp01(hits/7.));
                    const double score=w[k]+w[j]*std::min(12.,hits)+w[j+1]*rows+
                        w[j+2]*std::min(6.,risk)+w[j+3]*peak+w[j+4]*premature+
                        w[j+5]*std::min(5.,bulk)+w[j+6]*context+w[j+7]*std::min(2.,fast)+
                        w[j+8]*net+w[j+9]*clamp01(hits/std::max(1.,mass))-
                        w[97]*std::max(0.,worst-peak)-delay*(waitCost+w[98]);
                    if(option)laterValue=score;
                    else {firstValue=score;best=peak;}
                }
                if(firstValue<-1e6&&laterValue<-1e6)continue;
                val=firstValue;
                if(laterValue>firstValue){
                    const double alt=laterValue-waitCost*wait-w[89]*price*.01*(1.-net);
                    if(alt>hold){hold=alt;planned=i;}
                }
                if(firstValue<-1e6)continue;
            }
            if(!free){
                const double deficit=std::max(0.,reserve-(sun+income*wait-price))*.01;
                if(!blast)
                    val-=w[95]*deficit*clamp01(1.-best);
                val-=w[89]*price*.01*(1.-net);
                if(lift)val-=std::max(4.,w[96]);
                if(k!=Sun&&!blast)val-=w[97]*std::max(0.,worst-best);
                val-=waitCost*wait;
            }
            if(can)s[action]=std::max(s[action],val);
            else if(val>hold){hold=val;planned=i;}
        }
    }
    s[0]=hold+w[99];
    // A free spore costs the same half second as waiting, except if it
    // occupies the site reserved by the highest-scoring future purchase.
    for(int i=0;i<cells;++i){
        double& bid=s[1+Puff*54+i];
        if(i!=planned&&bid>-1e6)bid+=hold;
    }
    return s;
}
} // namespace nightsurge20
