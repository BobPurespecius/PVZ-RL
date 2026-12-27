// [9,16,15,27,14,8,17,31,48,24]. Slot 8 imitates a Puff-shroom.
// Visible positions and our earlier purchases are the only observations.
// Evaluate a complete purchase, execute its first legal action, then rescore.
namespace fogharvest20 {
constexpr int cells=54;
enum Card { Sun,Pad,Doom,Blow,Ice,Puff,Squash,Magnet,Copy,Sea };
constexpr double morph=3.2;
bool sporeCard(int k){return k==Puff||k==Copy||k==Sea;}
struct Memory {
    int tick=-1;
    int proposed=0;
    double balloonTraffic=0.;
    std::array<int,cells> kind{},age{};
    std::array<double,6> traffic{},metal{},loss{},spring{};
    std::array<double,cells> recharge{},confidence{};
    std::array<bool,cells> base{},mature{};
    std::array<bool,cells> seen{};
};
Memory memory;
void reset(){memory=Memory{};}

struct Slot {
    bool fog=false,water=false,pad=false,busy=false,spentSquash=false;
    int kind=-1;
    double hp=0.,y=0.,spent=0.;
};
struct Lane {
    int last=-1,outermost=-1,clear=0,asset=-1;
    double farm=0.,puffs=0.,blindPuffs=0.;
    double mouths=0.,crowd=0.,pressure=0.;
};
enum Gear { NoneMetal,Bucket,Football,Door,Stick,Box,Axe };
struct Enemy : TVThreat {
    Gear gear=NoneMetal;
    int order=0;
    double armor=0.,claimed=1e6,assets=0.,freezeAt=1e6,freezeTime=0.;
    bool air=false,back=false,tunnel=false,chews=false,spore=false,smash=false;
    bool pogo=false,chillOnly=false;
    double speedRisk=0.,stop=0.,home=0.,front=0.,mass=0.,bulk=0.;
    double travel(double dt) const {
        const double delay=std::clamp(dt-freezeAt,0.,freezeTime)*(chillOnly?.6:1.);
        return (back?-v:v)*std::max(0.,dt-stop-delay);
    }
    double eta(double distance) const {
        const double dt=stop+std::max(0.,distance)/v;
        if(dt<=freezeAt)return dt;
        return dt+(chillOnly?std::min(1.5*(dt-freezeAt),.6*freezeTime):freezeTime);
    }
};
// An occupied magnet can claim one new object when its visible charge
// animation ends. Use the same radius and tie-break order as Plant.cpp.
struct Pull { int id=-1; double time=1e6,rank=1e6; };
Pull attract(const std::vector<Enemy>& foes,int row,double x,double y,double wait){
    Pull best;
    for(int i=0;i<int(foes.size());++i){
        const auto& z=foes[i];
        const int dr=std::abs(row-z.r);
        if(z.gear==NoneMetal||dr>2||z.claimed<=wait)continue;
        const double dy=y+20.-std::clamp(y+20.,z.top,z.bottom);
        const double radius=z.eating&&wait<=z.stop?320.:270.;
        if(std::abs(dy)>radius)continue;
        double half=std::sqrt(std::max(0.,radius*radius-dy*dy));
        double at=wait,dx=z.travel(at)*80.;
        if(z.left-dx>std::min(double(BOARD_WIDTH),x+half)||z.right-dx<x-half){
            if(std::abs(dy)>270.)continue;
            half=std::sqrt(std::max(0.,270.*270.-dy*dy));
            const double dist=z.back?x-half-z.right:z.left-std::min(double(BOARD_WIDTH),x+half);
            if(dist<0.)continue;
            at=z.eta(dist/80.);
            if(at<wait||at>wait+6.)continue;
            dx=z.travel(at)*80.;
        }
        if(z.claimed<=at||z.x-dx/80.<=z.limit||z.left-dx>BOARD_WIDTH+1.e-6)continue;
        const double rank=std::hypot(x-z.left+dx,y-z.top)+80.*dr;
        if(at<best.time||(at==best.time&&(rank<best.rank||
           (rank==best.rank&&best.id>=0&&z.order<foes[best.id].order))))best={i,at,rank};
    }
    return best;
}
// Doom uses damage flags 127, which include
// balloons, tunnelling diggers and submerged snorkels. Doom's row range is
// only a first filter. Use the real 250 px circle even for a central pad.
double burn(const Enemy& z,int r,double sx,double y,double dt){
    if(std::abs(z.r-r)>3)return 0.;
    const double d=z.travel(dt);
    if(z.x-d<=z.limit||z.left-80.*d>WIDE_BOARD_WIDTH)return 0.;
    const double x=LAWN_XMIN+80.*(sx+d);
    const double dx=x-std::clamp(x,z.left,z.right),dy=y-std::clamp(y,z.top,z.bottom);
    constexpr double radius=250.;
    const double gap=radius*radius-dx*dx-dy*dy;
    return gap<0.?0.:.74+.26*clamp01(gap/(32.*radius));
}
// One spore can be spent only once. Process walkers from front to back.
// Damage is bounded by the firing window before the walker reaches the plant.
double spores(const Enemy& z,double sx,double start,double need,double& spent){
    if(!z.spore||z.back||need<=0.)return 0.;
    const double dx=z.x-sx;
    if(dx<=.02)return 0.;
    const double first=std::max({spent,start,dx<=3.32?0.:z.eta(dx-3.32)});
    const double last=z.eta(dx-.02);
    const double dealt=std::min(need,std::max(0.,last-first-.48)*20./1.43);
    if(dealt>0.)spent=first+dealt*1.43/20.;
    return dealt;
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
    double big=0.,young=0.;
    int emptyPads=0,hiddenCells=0;
    // A predicted placement is retained only if its packet really started
    // cooling on the next decision. Visible observations always override it.
    if(dt==kStep&&memory.proposed>0&&memory.proposed<=10*cells){
        const int i=(memory.proposed-1)%cells,k=(memory.proposed-1)/cells;
        if(cd[k]>0.){
            if(k==Pad){
                memory.base[i]=true;memory.kind[i]=-1;memory.confidence[i]=0.;
            }else{
                if(k==Sea||k==Doom)memory.base[i]=false;
                memory.kind[i]=k;
                memory.confidence[i]=1.;
                memory.age[i]=0;
                memory.mature[i]=false;
            }
        }
    }
    memory.proposed=0;
    for(int i=0;i<cells;++i){
        const int c=i%9,r=i/9;
        auto& a=board[i];
        a.fog=Fogged(b,r,c);
        a.water=b.IsPoolSquare(c,r);
        a.y=b.GridToPixelY(c,r)+40.;
        if(a.fog)++hiddenCells;else ++lanes[r].clear;
    }
    for(auto p:b.mPlants){
        const int r=p->mRow,c=p->mPlantCol;
        if(r<0||r>=6||c<0||c>=9)continue;
        auto& a=board[9*r+c];
        if(a.fog||p->mDead)continue;
        const int k=p->mSeedType==SEED_IMITATER?Copy:PlantKind(p->mSeedType);
        if(k<0||k>=10)continue;
        ++n[k];
        if(k==Pad){a.pad=true;continue;}
        a.kind=k;a.hp=p->mPlantHealth;
        if(k==Squash)a.spentSquash=p->mState==STATE_SQUASH_DONE_FALLING;
        if(k==Magnet)a.busy=p->mState==STATE_MAGNETSHROOM_SUCKING||
                            p->mState==STATE_MAGNETSHROOM_CHARGING;
        auto& l=lanes[r];
        if(k==Sun){
            ++l.farm;l.last=std::max(l.last,c);
            memory.mature[9*r+c]=p->mState==STATE_SUNSHROOM_BIG;
            if(memory.mature[9*r+c])++big;
        }
        if(sporeCard(k)){++l.puffs;l.outermost=std::max(l.outermost,c);}
        if(k==Magnet)l.asset=std::max(l.asset,c);
    }
    double pendingIce=1e6;
    for(int r=0;r<6;++r){
        memory.metal[r]*=std::exp(-dt*.00018);
        memory.spring[r]*=std::exp(-dt*.00020);
        memory.loss[r]*=std::exp(-dt*.00074);
    }
    for(int i=0;i<cells;++i){
        auto& a=board[i];
        if(a.fog){
            // Never turn a remembered plant into a confirmed attacker,
            // blocker or target for a shovel. Fade uncertain occupancy as
            // visible pressure rises. Legality still comes from Legal().
            const int k=memory.kind[i],r=i/9,c=i%9;
            auto& l=lanes[r];
            memory.seen[i]=false;
            memory.age[i]+=dt;
            memory.confidence[i]*=std::exp(-dt*(.00030+.000055*c+.00065*memory.traffic[r]));
            const double conf=memory.confidence[i];
            a.pad=memory.base[i];
            if(sporeCard(k)){
                l.puffs+=conf;l.blindPuffs+=conf;
                if(conf>.55)l.outermost=std::max(l.outermost,c);
            }else if(k==Sun){
                n[Sun]+=conf;l.farm+=conf;
                if(memory.mature[i])big+=conf;
            }else if(k==Magnet)n[k]+=conf;
            continue;
        }
        memory.confidence[i]=a.kind<0?0.:1.;
        memory.base[i]=a.pad;
        // Fog returning is not evidence that the player lost a farm.
        if(memory.seen[i]&&memory.kind[i]==Sun&&a.kind!=Sun)
            memory.loss[i/9]=1.;
        memory.seen[i]=true;
        memory.recharge[i]=a.busy?(memory.recharge[i]>0.?
            std::max(.01,memory.recharge[i]-.01*dt):15.):0.;
        if(a.kind!=memory.kind[i])memory.age[i]=0;
        memory.kind[i]=a.kind;
        memory.age[i]+=std::min(kStep,dt);
        if(a.kind==Sun&&memory.age[i]<1150)++young;
        if(a.kind==Ice)pendingIce=std::max(0.,1.-memory.age[i]*.01);
        if(a.pad&&a.kind<0)++emptyPads;
    }
    std::vector<Enemy> foes;
    memory.balloonTraffic*=std::exp(-dt*.00012);
    for(auto z:b.mZombies){
        const int r=z->mRow;
        if(r<0||r>=6)continue;
        const double x=ZombieX(*z);
        if(board[r*9+std::clamp(int(x),0,8)].fog)continue;
        if(!CanBreach(*z)||z->mBlowingAway||!z->EffectedByDamage(127U))continue;
        const auto rect=z->GetZombieRect();
        if(rect.mX>WIDE_BOARD_WIDTH)continue;
        const auto type=z->mZombieType;
        const auto phase=z->mZombiePhase;
        Enemy t{};
        t.r=r;t.x=x;t.limit=tvBreach(*z);t.eating=z->mIsEating;
        t.left=rect.mX;t.right=rect.mX+rect.mWidth;
        t.top=rect.mY;t.bottom=rect.mY+rect.mHeight;
        t.air=phase==PHASE_BALLOON_FLYING;
        if(t.air)memory.balloonTraffic=1.;
        t.back=z->IsWalkingBackwards();
        t.tunnel=phase==PHASE_DIGGER_TUNNELING;
        t.drive=type==ZOMBIE_ZAMBONI||type==ZOMBIE_CATAPULT;
        t.spore=z->EffectedByDamage(9U);t.smash=z->EffectedByDamage(13U);
        const bool pole=phase==PHASE_POLEVAULTER_PRE_VAULT||phase==PHASE_POLEVAULTER_IN_VAULT;
        const bool ride=phase==PHASE_DOLPHIN_RIDING||phase==PHASE_DOLPHIN_IN_JUMP;
        const bool pogo=type==ZOMBIE_POGO&&z->mHasObject;
        t.pogo=pogo;
        if(pogo)memory.spring[r]=1.;
        t.chews=!t.air&&!t.drive&&!t.tunnel&&!pole&&!ride&&!pogo;
        const bool direct=t.air||t.drive||t.tunnel||ride||pogo||phase==PHASE_SNORKEL_WALKING_IN_POOL;
        double v=direct?ZombieSpeed(*z):std::abs(WalkMotion(*z,
            b.mApp->ReanimationTryToGet(z->mBodyReanimID),!z->ZombieNotWalking()).mean)*100./80.;
        if(v<.035)v=.48*ZombieSpeed(*z);
        // The 80-tick high bounce has zero horizontal velocity, then a
        // forward leap. Project through both using the normal pogo pace
        // rather than extrapolating a stationary frame to the house.
        const bool chilled=z->IsMovingAtChilledSpeed();
        if(pogo){
            constexpr double pace=.45*100./80.;
            v=.65*pace+.35*std::clamp(v,pace,.91);
            if(phase==PHASE_POGO_HIGH_BOUNCE_1)t.stop=.40;
        }
        if(chilled&&(pogo||t.air||ride))v*=.40;
        t.v=std::clamp(v,.045,.95);
        t.speedRisk=std::max(clamp01((t.v-.17)/.32),double(pole||ride||pogo||type==ZOMBIE_JACK_IN_THE_BOX));
        t.hp=std::max(1,z->mBodyHealth-(z->CanLoseBodyParts()?z->mBodyMaxHealth/3-1:0))+
             std::max(0,z->mHelmHealth)+std::max(0,z->mShieldHealth);
        t.order=int(foes.size());
        if(z->mZombieHeight==HEIGHT_ZOMBIE_NORMAL&&phase!=PHASE_RISING_FROM_GRAVE){
            if(phase==PHASE_DIGGER_TUNNELING||phase==PHASE_DIGGER_STUNNED||
               phase==PHASE_DIGGER_WALKING){
                if(z->mHasObject)t.gear=Axe;
            }else if(pogo)t.gear=Stick;
            else if(z->mHelmType==HELMTYPE_PAIL||z->mHelmType==HELMTYPE_FOOTBALL){
                t.gear=z->mHelmType==HELMTYPE_FOOTBALL?Football:Bucket;
                t.armor=std::max(0,z->mHelmHealth);
            }else if(z->mShieldType==SHIELDTYPE_DOOR||z->mShieldType==SHIELDTYPE_LADDER){
                t.gear=Door;t.armor=std::max(0,z->mShieldHealth);
            }else if(phase==PHASE_JACK_IN_THE_BOX_RUNNING)t.gear=Box;
        }
        if(t.gear!=NoneMetal)memory.metal[r]=1.;
        // HitIceTrap applies 20 s of chill before testing CanBeFrozen.
        // A bouncing pogo or flying balloon slows to 40% but does not
        // receive the full immobilization or the 20 points of damage.
        t.canSlow=z->CanBeChilled()&&!chilled;
        t.chillOnly=!z->CanBeFrozen();
        if(t.eating)t.stop=1.2;
        if(z->mIceTrapCounter>0)t.stop=board[r*9].water?1.5:2.3;
        if(pendingIce<2.&&t.canSlow&&t.x-t.travel(pendingIce)>t.limit){
            t.freezeAt=pendingIce;
            t.freezeTime=t.chillOnly?20.:board[r*9].water?3.:5.;
            if(!t.chillOnly)t.damage+=20.;
        }
        const double back=type==ZOMBIE_FOOTBALL||type==ZOMBIE_POLEVAULTER||
                          phase==PHASE_DOLPHIN_WALKING_IN_POOL?60.:0.;
        t.squashMin=x-CellX(t.right+20.+back);
        t.squashMax=x-CellX(t.left-25.-(t.eating?110.:70.));
        if(phase==PHASE_POLEVAULTER_PRE_VAULT)t.squashMax=x-CellX(t.left+20.);
        ++lanes[r].crowd;
        if(t.chews)++lanes[r].mouths;
        foes.push_back(t);
    }
    for(int r=0;r<6;++r)memory.traffic[r]=std::max(memory.traffic[r]*std::exp(-dt*.00065),
                                                   clamp01(lanes[r].crowd/3.));
    if(std::none_of(ready.begin(),ready.end(),[](bool a){return a;}))return s;
    std::sort(foes.begin(),foes.end(),[](const auto& a,const auto& b){return a.left<b.left;});
    std::array<bool,cells> used{};
    for(int pass=0;pass<int(n[Magnet]);++pass){
        Pull hit;int chosen=-1;
        for(int i=0;i<cells;++i){
            const auto& a=board[i];
            if(a.kind!=Magnet||used[i]||memory.recharge[i]>6.)continue;
            const Pull p=attract(foes,i/9,b.GridToPixelX(i%9,i/9),a.y-40.,memory.recharge[i]);
            if(p.id>=0&&p.time<hit.time){hit=p;chosen=i;}
        }
        if(chosen<0||hit.time>6.)break;
        used[chosen]=true;
        auto& z=foes[hit.id];z.claimed=hit.time;
        // Only armor removal subtracts HP. An axe, stick or box leaves
        // its bearer alive and merely changes the subsequent danger.
        z.hp=std::max(1.,z.hp-z.armor/(1.+hit.time*.055));
        if(z.gear==Box||z.gear==Stick)z.speedRisk*=.4+.6*clamp01(hit.time/6.);
    }
    double worst=0.,pressure=0.,earliest=100.,mass=0.,springRisk=0.;
    double airDeadline=1e6,closeRisk=0.;
    std::array<bool,cells> claimed{};
    for(auto& z:foes){
        auto& l=lanes[z.r];
        double stall=0.;
        for(int i=0;i<cells&&z.damage<z.hp;++i){
            auto& a=board[i];
            const int k=a.kind;
            if(k<0)continue;
            const double sx=i%9+.5,dx=z.x-sx;
            if(k==Doom){
                if(burn(z,i/9,sx,a.y,std::max(0.,1.-memory.age[i]*.01))>0.)z.damage=z.hp;
            }
            // Estimate exposure to visible special walkers without reading
            // the jack's random fuse or an unseen miner's position.
            if(k==Blow&&z.air&&memory.age[i]<=50)z.damage=z.hp;
            if((k==Sun||k==Magnet)&&std::abs(i/9-z.r)<=1){
                if(z.gear==Box)
                    z.assets+=clamp01(1.-std::hypot(dx,1.1*(i/9-z.r))/2.6);
                else if(i/9==z.r&&(z.gear==Axe||z.gear==Stick))z.assets+=.45;
            }
            if(i/9!=z.r)continue;
            if(k==Squash&&!a.spentSquash&&z.smash&&!claimed[i]&&dx>=z.squashMin){
                z.damage+=1800.;claimed[i]=true;
            }
            if(sporeCard(k)&&z.chews&&dx>=-.1)
                stall+=.01*a.hp/std::max(1.,l.mouths*.65);
        }
        if(z.damage>=z.hp)continue;
        if(z.spore)for(int i=z.r*9;i<z.r*9+9;++i){
            auto& a=board[i];
            if(sporeCard(a.kind)){
                // A morphing Imitater blocks immediately but cannot shoot.
                const double readyIn=a.kind==Copy?std::max(0.,morph-memory.age[i]*.01):0.;
                const double reliability=z.pogo?.68+.32*clamp01(1.-z.claimed/4.):1.;
                z.damage+=reliability*std::clamp(w[80],.25,1.)*
                    spores(z,i%9+.5,readyIn,z.hp-z.damage,a.spent);
            }
        }
        z.remaining=clamp01((z.hp-z.damage)/std::max(80.,z.hp));
        // One hit to decapitation still means a live breacher. Restore
        // urgency only if the existing line cannot deliver even that hit.
        if(z.hp<=20.&&z.damage<.25&&!z.air&&!z.back&&!z.tunnel)
            z.remaining=std::max(z.remaining,.87*clamp01((3.25-z.x)/1.55));
        z.mass=.08+.92*z.remaining;
        z.bulk=std::min(2.,std::max(0.,z.hp-z.damage)/600.);
        // Diggers turn toward the income plants before leaving to the right.
        // A balloon going overhead threatens the house but not production.
        z.home=z.back?65.:z.eta(z.x-.15)+std::min(5.,stall);
        z.front=l.last<0||z.air?z.home:z.back?z.eta(-z.x):
            z.eta(z.x-l.last-1.)+std::min(4.,stall);
        if(l.asset>=0&&z.x>l.asset+.2&&!z.air&&!z.back)
            z.front=std::min(z.front,z.eta(z.x-l.asset-.92)+std::min(3.,stall)+2.);
        const double caution=std::clamp(w[81],.45,1.6);
        const double u=1./(1.+std::pow(z.home/(9.*caution),2.));
        const double m=1./(1.+std::pow(z.front/(8.*caution),2.));
        const double exposedSpring=z.pogo?clamp01(z.claimed/4.):0.;
        const double factor=1.+w[82]*z.speedRisk+w[83]*exposedSpring;
        z.risk=std::max(.01,(.06+w[84]*u+w[85]*m)*factor*z.mass);
        // Diggers emerge behind the lawn and walk toward the right.
        // They endanger production without posing a direct house breach.
        if(z.tunnel||z.back)z.risk*=z.tunnel?.36:.18;
        z.risk+=.38*clamp01(z.assets)*clamp01(z.claimed/5.);
        if(z.air){
            const double flight=z.eta(z.x-z.limit);
            airDeadline=std::min(airDeadline,flight);
            // A passing balloon cannot eat the formation. Distinguish the
            // deadline of the next blow from a ground breach this instant.
            z.risk*=.30+.70*clamp01((8.-flight)/6.);
        }
        springRisk=std::max(springRisk,z.risk*exposedSpring);
        if(!z.back&&!z.tunnel&&z.remaining>.20){
            const double toLoss=z.eta(z.x-z.limit)+std::min(4.,stall);
            const double alarm=std::max(clamp01((6.-toLoss)/4.),
                exposedSpring*clamp01((4.-z.x)/2.5));
            closeRisk=std::max(closeRisk,alarm*clamp01(z.risk/1.5));
        }
        l.pressure=std::max(l.pressure,z.risk);
        worst=std::max(worst,z.risk);pressure+=z.risk;mass+=z.mass;
        if(z.remaining>.2)earliest=std::min(earliest,std::min(z.home,z.front+3.));
    }
    const double farms=n[Sun],income=std::max(.05,(.62*(farms-big)+1.03*big+.22*young)*std::clamp(w[86],.55,1.4));
    const double net=clamp01(income/9.),cash=clamp01(sun/350.),rush=clamp01(pressure/3.);
    const double safety=clamp01(earliest/18.);
    const double blind=double(hiddenCells)/cells;
    // Save for a blow only after air traffic was observed. A distant
    // balloon allows time for new sun to arrive before that purchase.
    const double buffer=std::max(memory.balloonTraffic*clamp01(.35+blind),
                                  clamp01((13.-airDeadline)/9.));
    const double reserve=std::max(0.,w[90]*net+w[91]*clamp01(mass/4.)+w[92]*buffer);
    const double waitCost=std::max(.09,w[87]+w[88]*clamp01(worst)-.1*net);
    const double recentLoss=*std::max_element(memory.loss.begin(),memory.loss.end());
    const double exposed=clamp01(pressure+.8*recentLoss);
    double hold=0.;
    int planned=-1;
    for(int i=0;i<cells;++i){
        const int r=i/9,c=i%9;
        const auto& a=board[i];
        const auto& l=lanes[r];
        if(!a.fog&&b.IsIceAt(c,r))continue;
        const bool lift=a.kind>=0;
        if(lift&&(!sporeCard(a.kind)||!Legal(b,kFirstShovel+i)))continue;
        const double sx=c+.5,depth=c/8.;
        double danger=0.,crush=0.,bite=1e6;
        const double depthRisk=clamp01((2.45-sx)/1.5)*(1.-.70*net);
        const double guard=l.asset>=0&&c>l.asset?clamp01(1.-std::abs(c-l.asset-1.)/2.5):0.;
        for(const auto& z:foes){
            if(z.r!=r||z.mass<=0.||z.air||z.tunnel)continue;
            const double dx=(z.x-sx)*(z.back?-1.:1.);
            if(dx<-.35)continue;
            const double eta=z.eta(dx-.48);
            if(z.chews)bite=std::min(bite,eta);
            danger=std::max(danger,z.mass/(1.+eta/6.));
            if(z.drive)crush+=clamp01((2.2-eta)/1.7);
        }
        const int padAction=1+54*Pad+i;
        const bool padSite=a.water&&!lift&&(!a.pad||(a.fog&&ready[Pad]&&Legal(b,padAction)));
        if(padSite&&ready[Pad]&&Legal(b,padAction)){
            // A spare pad is optional. The combined attack below can bid on
            // the very same action whether or not speculative setup pays.
            const double space=clamp01(1.-std::abs(sx-std::max(1.,l.clear-1.5))/4.);
            s[padAction]=w[1]+w[93]*cash+w[94]*emptyPads+w[19]*space-
                3.*danger-std::max(0.,reserve+cost[Pad]-sun)*.025;
        }
        for(int k=0;k<10;++k){
            if(k==Pad)continue;
            const bool free=sporeCard(k);
            const bool blast=k==Doom;
            const bool setup=padSite&&k!=Sea;
            if(k==Sea&&!padSite)continue;
            if(free&&(!ready[k]||lift))continue;
            if(setup&&(k==Ice||k==Sun||k==Blow))continue;
            if(lift&&((!blast&&k!=Magnet&&k!=Squash)||!ready[k]||(a.water&&!a.pad)))continue;
            const int first=setup?Pad:k;
            const int action=lift?kFirstShovel+i:1+54*first+i;
            // Only public legal actions are queried in fog. Never test
            // hypothetical future plantings or occupied cells there.
            const bool can=lift||(ready[first]&&Legal(b,action));
            if(!can&&(a.fog||ready[first]||
                b.CanPlantAt(c,r,kSeeds[first==Copy?Puff:first])!=PlantingReason::PLANTING_OK))continue;
            const double price=cost[k]+(setup?cost[Pad]:0.);
            const double prep=setup?std::max(cd[Pad],(cost[Pad]-sun)/income):0.;
            const double wait=std::max({cd[k],(price-sun)/income,prep+((setup||lift)?.5:0.)});
            if(wait>35.)continue;
            double val=w[k],best=0.,urgent=0.;
            if(k==Sun){
                val+=w[10]*farms+w[11]*l.farm+w[12]*depth+w[13]*progress+w[14]*cash+
                    w[15]*danger+w[16]*clamp01(worst)+w[17]*rush+w[18]*std::max(0.,farms-11.)+
                    w[67]*a.water+w[36]*memory.loss[r]+2.*w[56]*a.fog;
                const double runway=clamp01((.95-progress)*4.);
                const double safeSite=clamp01(1.-2.*danger)*(1.-a.fog)*
                    (1.-.74*clamp01(worst))*(1.-closeRisk);
                const double returnWindow=runway*safeSite*clamp01((farms-8.)/3.);
                // Soften the previous saturation term in defensible cells.
                val+=returnWindow*(.55*std::max(0.,-w[13])-
                    .65*w[18]*std::clamp(farms-11.,0.,2.));
            }else if(free){
                double spent=0.,gain=0.,timing=0.,protect=0.;
                const double fireAt=wait+(k==Copy?morph:0.);
                for(const auto& z:foes){
                    if(z.r!=r||z.mass<=0.||z.back||z.air||z.tunnel)continue;
                    const double dx=z.x-sx;
                    if(dx<-.22)continue;
                    const double need=std::max(0.,z.hp-z.damage);
                    const double raw=spores(z,sx,fireAt,need,spent);
                    const double threshold=z.hp<=20.&&z.remaining>.30?1.:80.;
                    const double use=clamp01(raw/std::max(threshold,need));
                    gain+=raw/200.;best=std::max(best,use*z.risk);
                    timing=std::max(timing,z.remaining*clamp01(1.-std::abs(dx-z.travel(fireAt)-2.95)/3.));
                    if(z.chews&&c>l.last)
                        protect=std::max(protect,z.risk/(1.+std::max(0.,dx)/1.6));
                }
                // Leave safe rear positions available for income. Advance
                // the screen with visibility and protect active magnets.
                const double line=std::clamp(l.clear+w[40],2.5,5.8);
                const double headroom=clamp01((bite-fireAt)/4.);
                const double hiddenCount=memory.confidence[i]*(a.fog&&sporeCard(memory.kind[i]));
                const double scout=a.fog?clamp01(1.-std::abs(sx-line)/2.):0.;
                val+=w[50]*std::min(2.,gain)+w[51]*best+w[52]*timing+w[53]*protect+
                    w[54]*l.puffs+w[55]*std::abs(sx-line)/4.+w[56]*a.fog+
                    w[66]*memory.traffic[r]+w[69]*danger+w[71]*(l.outermost<0)+
                    w[43]*guard+w[44]*depthRisk+w[45]/(1.+l.puffs)+
                    w[46]*(l.blindPuffs*.45+hiddenCount)+w[47]*a.pad+w[49]*scout;
                // When both versions are ready a slow copy can prepare a
                // safe lane and preserve the instant packet for an emergency.
                if(k==Copy)val+=w[41]*headroom+w[42]*clamp01((fireAt-bite)/morph);
                // A free puff can cover water via one paid pad. Its
                // opportunity cost falls when the aquatic card is reloading
                // and there is already a visible threat in that lane.
                if(setup)val+=w[39]*(1.-.65*clamp01(l.pressure)*clamp01(cd[Sea]/8.));
            }else if(k==Magnet){
                const double px=b.GridToPixelX(c,r);
                const Pull pick=attract(foes,r,px,a.y-40.,wait);
                double future=0.,overlap=0.,strip=0.,disarm=0.;
                for(int q=0;q<6;++q)if(std::abs(q-r)<=2)
                    future+=(memory.metal[q]*(1.+.25*memory.traffic[q])+
                        .65*memory.spring[q])/(1.+.6*std::abs(q-r));
                for(int j=0;j<cells;++j)if(board[j].kind==Magnet)
                    overlap+=clamp01(1.-std::hypot(80.*(j%9-c),board[j].y-a.y)/315.)*
                        (1.-.5*clamp01(memory.recharge[j]/8.));
                if(pick.id>=0){
                    const auto& z=foes[pick.id];
                    const double soon=1./(1.+(pick.time-wait)/4.);
                    const double cover=.46+.54*clamp01(.55*lanes[z.r].puffs);
                    const double protectedValue=z.pogo?1.:.68+.32*clamp01(z.assets);
                    const double fraction=clamp01(z.armor/std::max(100.,z.hp));
                    const double tool=z.gear==Box?1.15:z.gear==Stick?1.25:
                                      z.gear==Axe?(z.tunnel?1.2:.15):0.;
                    if(z.mass>0.&&pick.time+.15<z.eta(z.x-z.limit)){
                        strip=soon*cover*std::min(1.45,z.armor/850.);
                        disarm=soon*tool*protectedValue;
                        best=soon*z.risk*std::max(fraction*cover,tool*.77);
                        if(z.pogo){
                            const double target=z.x-z.travel(pick.time);
                            const double beyond=clamp01((c-target+.5)/2.8);
                            const double room=clamp01((target-.45)/2.35);
                            const double reliable=(1.-beyond*(.12+.40*a.fog))*(.21+.79*room);
                            disarm*=reliable;best*=reliable;
                        }
                    }
                }
                val+=w[30]*strip+w[31]*disarm+w[32]*best+w[33]*danger+
                    w[34]*std::min(3.,future)+w[35]*(overlap+.35*n[Magnet])+
                    .55*guard-2.*a.fog;
                // Reserve a covered interception point after observed jumps.
                val+=w[34]*memory.spring[r]*clamp01((sun-price)/125.)*
                    clamp01(1.-std::abs(sx-l.clear+.75)/3.)*
                    clamp01(1.-danger-overlap)*(1.-a.fog);
            }else if(k==Blow){
                // Blow-away triggers after 50 ticks and catches all flying
                // balloons. Spend early for a group or for useful visibility.
                // A distant single balloon leaves time for the next arrivals.
                double airCount=0.,deadline=1e6;
                for(const auto& z:foes){
                    if(!z.air||z.mass<=0.||z.x-z.travel(wait+.5)<=z.limit)continue;
                    deadline=std::min(deadline,z.eta(z.x-z.limit)-wait-.5);
                    best=std::max(best,z.risk);airCount+=1.;
                }
                if(airCount<=0.&&blind<=0.)continue;
                const double closing=1./(1.+deadline*deadline/38.);
                const double group=clamp01((airCount-1.)/2.);
                const double patrol=clamp01((cost[Doom]+cost[Blow]-sun)/125.);
                const double conflict=clamp01(springRisk)*clamp01((cost[Magnet]+cost[Blow]-sun)/100.);
                const double need=airCount>0.?(.22+.78*closing):0.;
                val+=w[64]*need+w[65]*best+w[48]*group+
                    w[68]*blind*net+w[70]*blind*cash-1.25*danger;
                val+=w[38]*(airCount>0.?conflict*(1.-closing):patrol+.45*conflict);
                if(airCount>0.)best=std::max(best,closing);
            }else if(k==Ice){
                if(pendingIce<2.)continue;
                double cold=0.,fast=0.;
                for(const auto& z:foes){
                    if(!z.canSlow||z.mass<=0.||z.x-z.travel(wait+1.)<=z.limit)continue;
                    const double factor=z.pogo?1.18:z.air?.52:board[9*z.r].water?.72:1.;
                    cold+=z.mass*factor;urgent+=z.risk*factor;
                    best=std::max(best,z.risk);fast+=z.speedRisk*z.mass;
                }
                if(cold<=0.)continue;
                const double reload=clamp01((cd[Doom]-wait)/12.);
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
                    // Squash hits around 1.8 s after locking. The plant can
                    // lose a vaulting target before its second look at 1.25 s.
                    const double gap=std::max(0.,dx-z.squashMax);
                    const double trigger=wait+gap/z.v;
                    if(z.x-z.travel(trigger+1.8)<=z.limit)continue;
                    const bool outrun=z.pogo&&z.x-sx-z.travel(trigger+1.25)<z.squashMin;
                    const double effect=(outrun?.35:1.)/(1.+gap*.23/z.v);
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
                constexpr int j=20;
                double firstValue=-1e7,laterValue=-1e7;
                const int options=(!lift&&wait<1.&&safety>.14)?2:1;
                for(int option=0;option<options;++option){
                    const double delay=option?1.5:0.;
                    const double fuse=wait+1.+delay;
                    double hits=0.,bulk=0.,rows=0.,fast=0.,peak=0.,risk=0.;
                    std::array<double,6> covered{};
                    for(const auto& z:foes){
                        if(z.mass<=0.)continue;
                        const double airOption=z.air&&cd[Blow]+.5<z.eta(z.x-z.limit)&&sun>=cost[Blow]?.27:1.;
                        const double effect=burn(z,r,sx,a.y,fuse)*airOption;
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
                    const double context=double(a.water);
                    const double lockout=clamp01((cd[Ice]-wait-delay)/24.)*
                        (1.-clamp01(peak/1.65))*(1.-clamp01(hits/7.));
                    const double score=w[k]+w[j]*std::min(12.,hits)+w[j+1]*rows+
                        w[j+2]*std::min(6.,risk)+w[j+3]*peak+w[j+4]*premature+
                        w[j+5]*std::min(5.,bulk)+w[j+6]*context+w[j+7]*std::min(2.,fast)+
                        w[j+8]*net+w[j+9]*clamp01(hits/std::max(1.,mass))-
                        w[97]*(std::max(0.,worst-peak)+lockout)-delay*(waitCost+w[98]);
                    if(option)laterValue=score;
                    else {firstValue=score;best=peak;}
                }
                if(firstValue<-1e6&&laterValue<-1e6)continue;
                val=firstValue;
                if(laterValue>firstValue){
                    // Only defer a shot at an affordable, unlocked location.
                    // An idle water tile still needs its pad before the shot.
                    const double alt=laterValue-waitCost*wait+(setup?w[1]:0.)-
                        w[89]*price*.01*(1.-net)-3.*crush;
                    const double laterBid=alt*(1.-.48*closeRisk);
                    if(laterBid>hold){hold=laterBid;planned=i;}
                }
                if(firstValue<-1e6)continue;
            }
            if(!free||setup){
                const double deficit=std::max(0.,reserve-(sun+income*wait-price))*.01;
                if(!blast)
                    val-=w[95]*deficit*clamp01(1.-best);
                if(k==Sun||k==Magnet||setup){
                    const double missing=cost[Squash]-sun+price-income*std::min(8.,cd[Squash]);
                    val+=w[37]*exposed*clamp01(missing/50.)*clamp01(1.-best);
                }
                val-=w[89]*price*.01*(1.-net);
                if(setup)val+=w[1];
                if(lift&&best<=0.)continue;
                if(lift)val-=std::max(4.,w[96]);
                if(k!=Sun&&!blast&&!free)val-=w[97]*std::max(0.,worst-best);
                val-=waitCost*wait+3.*crush;
            }
            if(can)s[action]=std::max(s[action],val);
            // A late second packet doesn't justify spending the remaining
            // sun on a pad now. Re-evaluate the whole plan after the wait.
            const double late=setup?std::max(0.,wait-prep-1.):0.;
            const double delayCost=clamp01(wait/3.)*closeRisk;
            const double futureBid=(val+.07*late)*(1.-.66*delayCost);
            if((!can||late>0.)&&futureBid>hold){
                hold=futureBid;planned=i;
            }
        }
    }
    s[0]=hold+w[99];
    // A free spore costs the same half second as waiting, except if it
    // occupies the site reserved by the highest-scoring future purchase.
    for(int k:{Puff,Copy,Sea})for(int i=0;i<cells;++i){
        double& bid=s[1+k*54+i];
        if(i!=planned&&bid>-1e6)bid+=hold*(1.-.58*closeRisk);
    }
    memory.proposed=int(std::max_element(s.begin(),s.end())-s.begin());
    return s;
}
} // namespace fogharvest20
