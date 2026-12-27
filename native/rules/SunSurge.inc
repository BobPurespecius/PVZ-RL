// Day: sunflower, star, doom, coffee, ice, mine, squash, cherry, pepper, nut.
// Pool: lily pad replaces the second card, star replaces the last one.
// No level or wave schedule. Current cards, plant ages and visible geometry
// determine both economic headroom and which groups can be covered in time.
namespace sunsurge20 {
constexpr int cells=54;
struct Memory {
    int tick=-1;
    std::array<int,cells> kind{},age{},coffee{};
};
Memory history;
void reset(){history=Memory{};}
struct Target:TVThreat {
    bool giant=false,pogo=false,pole=false,box=false,chews=false,launch=false;
    bool sled=false,diver=false,dolphin=false,squashable=false;
    double speedRisk=0.,home=0.,front=0.,weight=0.,stop=0.,stall=0.,stopX=0.;
    double freezeAt=1e6,projected=0.,cluster=0.;
    double travel(double seconds)const{
        double d=v*std::max(0.,seconds-stop-std::clamp(seconds-freezeAt,0.,5.));
        if(stall>0.&&d>stopX)d=std::max(stopX,d-v*stall);
        return d;
    }
    double timeTo(double dx)const{
        const double t=std::max(0.,dx)/v+stop+(stall>0.&&dx>stopX?stall:0.);
        return t+(t>freezeAt?5.:0.);
    }
};
struct Lane {
    int flowers=0,last=-1,wall=-1,empty=0,stars=0,starFront=-1;
    bool playable=false;
    double wallHP=0.,chewing=0.,cover=0.,pressure=0.,traffic=0.,ice=0.;
};
struct Slot {
    int kind=-1;
    bool pad=false,bean=false,armed=false,asleep=false,busy=false;
    double y=0.,hp=0.;
};
// Estimate vertical and diagonal crossing windows and the single backward
// ray. Row spacing differs between the pool and the three/five lane lawn.
double rays(int i,int r,double x,double v,double spacing){
    double sx=i%9+.5;
    if(r==i/9)return x<sx-.23?std::max(0.,x+.15)/(1.43*v):0.;
    double dy=std::abs((r-i/9)*spacing+.1875);
    double vertical=std::clamp(x-sx+.43-dy*v/4.16,0.,.86);
    double diagonal=std::clamp(x-sx-1.73205*dy+.95-2.*dy*v/4.16,0.,1.90);
    return (vertical+diagonal)/(1.43*v);
}
double incoming(int i,const Target& z,double spacing,double delay){
    if(!z.ground||z.x-z.travel(delay)<=z.limit)return 0.;
    const double x=z.x-z.travel(delay);
    double shots=rays(i,z.r,x,z.v,spacing);
    // Slowing extends the physical firing window only while a ray crosses
    // the target. Stars cannot hit a snorkeler until it surfaces.
    const double dx=x-(i%9+.5),dy=std::abs((z.r-i/9)*spacing+.1875);
    if(i/9!=z.r&&z.stop+z.stall>delay){
        double hold=std::min(5.,z.stop+z.stall-delay);
        double gap=dx-z.stopX;
        shots+=hold/1.43*std::max(clamp01(1.-std::abs(gap)/.48),
            clamp01(1.-std::abs(gap-1.73205*dy)/1.1));
    }
    return 20.*shots/(1.+.24*z.cluster);
}
double hit(const Target& z,int r,double x,double y,int k,double delay){
    if(std::abs(z.r-r)>(k==2?3:k==7?1:0))return 0.;
    double dx=z.travel(delay);
    if(z.x-dx<=z.limit||z.left-80.*dx>WIDE_BOARD_WIDTH)return 0.;
    if(k==8)return 1.;
    double px=LAWN_XMIN+80.*(x+dx),py=y;
    px-=std::clamp(px,z.left,z.right);
    py-=std::clamp(py,z.top,z.bottom);
    const double radius=k==2?250.:115.;
    // The margin downweights a barely grazing prediction.
    const double gap=radius*radius-px*px-py*py;
    return gap<0.?0.:.7+.3*clamp01(gap/(32.*radius));
}
TVScores scores(Board& b,const TVWeights& w){
    TVScores s;s.fill(-1e7);s[0]=0.;
    if(b.mMainCounter<history.tick)reset();
    const int elapsed=history.tick<0?0:b.mMainCounter-history.tick;
    history.tick=b.mMainCounter;
    const double sun=b.mSunMoney+b.CountSunBeingCollected();
    const bool pool=b.StageHasPool();
    const int star=pool?9:1;
    const double spacing=pool?85./80.:100./80.;
    const double progress=double(b.mCurrentWave)/std::max(1,b.mNumWaves);
    std::array<Slot,cells> board{};
    std::array<Lane,6> lanes{};
    int active=0;
    for(int r=0;r<6;++r)if(b.RowCanHaveZombies(r)){
        lanes[r].playable=true;++active;
    }
    std::vector<int> shooters;
    std::array<double,10> cd{},cost{},n{};
    std::array<bool,10> ready{};
    for(int k=0;k<10;++k){
        auto& card=b.mSeedBank->mSeedPackets[k];
        cost[k]=b.GetCurrentPlantCost(card.mPacketType,card.mImitaterType);
        cd[k]=CoolingTicks(card)*.01;
        ready[k]=card.CanPickUp();
    }
    for(auto p:b.mPlants){
        if(p->mDead||p->mRow<0||p->mRow>=6||p->mPlantCol<0||p->mPlantCol>=9)continue;
        int r=p->mRow,c=p->mPlantCol,i=r*9+c,k=PlantKind(p->mSeedType);
        if(k<0||k>=10)continue;
        Slot& a=board[i];
        Lane& l=lanes[r];
        ++n[k];
        if(k==1&&pool){a.pad=true;continue;}
        if(k==3){a.bean=true;continue;}
        a.kind=k;a.hp=p->mPlantHealth;
        a.armed=p->mState==STATE_POTATO_ARMED;
        a.asleep=p->mIsAsleep;
        a.busy=p->mState==STATE_SQUASH_DONE_FALLING;
        if(k==star){
            shooters.push_back(i);++l.stars;
            l.starFront=std::max(l.starFront,c);
        }
        if(k==0){l.last=std::max(l.last,c);++l.flowers;}
        if(!pool&&k==9&&c>l.wall&&!b.GetLadderAt(c,r)){l.wall=c;l.wallHP=a.hp;}
    }
    double pendingIce=1e6,firstCycle=0.;
    for(int i=0;i<cells;++i){
        auto& a=board[i];a.y=b.GridToPixelY(i%9,i/9)+40.;
        if(history.kind[i]!=a.kind){history.age[i]=0;history.coffee[i]=0;}
        history.age[i]+=std::min(elapsed,kStep);history.kind[i]=a.kind;
        if(a.bean||history.coffee[i]>0)history.coffee[i]+=std::min(elapsed,kStep);
        if(a.kind==4&&history.coffee[i]>0)pendingIce=std::max(0.,3.-history.coffee[i]*.01);
        if(a.kind==0)firstCycle+=clamp01((1250.-history.age[i])/950.);
        if(!lanes[i/9].playable)continue;
        if(b.IsIceAt(i%9,i/9))lanes[i/9].ice+=1.;
        else if(a.kind<0)++lanes[i/9].empty;
    }
    if(std::none_of(ready.begin(),ready.end(),[](bool x){return x;}))return s;
    for(int i:shooters)for(int rr=0;rr<6;++rr)if(lanes[rr].playable)
        lanes[rr].cover+=rays(i,rr,9.3,.16,spacing)*.1;
    std::vector<Target> foes;
    foes.reserve(b.mZombies.mSize);
    for(auto z:b.mZombies){
        int r=z->mRow;
        if(r<0||r>=6||!CanBreach(*z))continue;
        const auto type=z->mZombieType;
        const auto phase=z->mZombiePhase;
        if(type==ZOMBIE_BUNGEE)continue;
        const auto rect=z->GetZombieRect();
        if(rect.mX>WIDE_BOARD_WIDTH||!z->EffectedByDamage(127U)||phase==PHASE_IMP_GETTING_THROWN)continue;
        Target t{};
        t.r=r;t.x=ZombieX(*z);t.limit=tvBreach(*z);t.eating=z->mIsEating;
        t.left=rect.mX;t.right=t.left+rect.mWidth;
        t.top=rect.mY;t.bottom=t.top+rect.mHeight;
        t.giant=type==ZOMBIE_GARGANTUAR||type==ZOMBIE_REDEYE_GARGANTUAR;
        t.box=type==ZOMBIE_JACK_IN_THE_BOX;
        t.drive=type==ZOMBIE_CATAPULT||type==ZOMBIE_ZAMBONI;
        t.sled=z->IsBobsledTeamWithSled();
        t.diver=type==ZOMBIE_SNORKEL&&z->mInPool&&!z->mIsEating;
        t.dolphin=phase==PHASE_DOLPHIN_RIDING||phase==PHASE_DOLPHIN_IN_JUMP;
        t.squashable=!t.sled&&!t.dolphin&&phase!=PHASE_DOLPHIN_INTO_POOL&&
            phase!=PHASE_SNORKEL_INTO_POOL&&phase!=PHASE_POLEVAULTER_IN_VAULT&&
            z->EffectedByDamage(13U);
        t.ground=z->EffectedByDamage(1U)&&phase!=PHASE_SNORKEL_WALKING_IN_POOL;
        t.pogo=type==ZOMBIE_POGO&&z->mHasObject;
        t.pole=phase==PHASE_POLEVAULTER_PRE_VAULT||phase==PHASE_POLEVAULTER_IN_VAULT;
        // Helmets and screen doors change expected star damage. Burn
        // still receives full credit when the visible target fits a blast.
        t.hp=std::max(1,z->mBodyHealth-(z->CanLoseBodyParts()?z->mBodyMaxHealth/3-1:0))+
            std::max(0,z->mHelmHealth)+std::max(0,z->mShieldHealth);
        auto anim=b.mApp->ReanimationTryToGet(z->mBodyReanimID);
        double v=t.pogo||t.drive||t.sled?ZombieSpeed(*z):
            t.diver||t.dolphin?ZombieSpeed(*z)*(z->IsMovingAtChilledSpeed()?.4:1.):
            std::abs(WalkMotion(*z,anim,!z->ZombieNotWalking()).mean)*100./80.;
        if(v<.035)v=.49*ZombieSpeed(*z);
        t.v=std::clamp(v,.045,.90);
        t.speedRisk=std::max(clamp01((t.v-.17)/.32),
            double(t.pogo||t.pole||t.box||t.dolphin||t.sled||t.drive));
        const bool back=type==ZOMBIE_FOOTBALL||type==ZOMBIE_POLEVAULTER||
            type==ZOMBIE_IMP||phase==PHASE_DOLPHIN_WALKING_IN_POOL;
        t.squashMin=t.x-CellX(t.right+20.+(back?60.:0.));
        t.squashMax=t.x-CellX(t.left-25.-(t.eating?110.:70.));
        if(phase==PHASE_POLEVAULTER_PRE_VAULT)t.squashMax=t.x-CellX(t.left+20.);
        t.chews=!t.pogo&&!t.pole&&!t.giant&&!t.drive&&!t.sled&&!t.dolphin;
        t.launch=phase==PHASE_CATAPULT_LAUNCHING||phase==PHASE_CATAPULT_RELOADING;
        t.canSlow=z->CanBeFrozen()&&!z->IsMovingAtChilledSpeed();
        // Only use visible immobilization, never the remaining random duration.
        if(t.launch)t.stop=3.;
        if(z->mIceTrapCounter>0)t.stop=2.35;
        if(pendingIce<4.&&t.canSlow&&t.x-t.v*pendingIce>t.limit)t.freezeAt=pendingIce;
        if(t.chews&&lanes[r].wall>=0&&t.x>lanes[r].wall+.2)lanes[r].chewing+=1.;
        lanes[r].traffic+=1.;
        foes.push_back(t);
    }
    std::sort(foes.begin(),foes.end(),[](const auto& a,const auto& b){return a.left<b.left;});
    std::array<bool,cells> claimed{};
    double worst=0.,pressure=0.,earliest=100.,mass=0.;
    for(auto& z:foes){
        Lane& l=lanes[z.r];
        if(l.traffic>1.)for(const auto& a:foes)
            if(&a!=&z&&a.r==z.r&&a.ground)z.cluster+=clamp01((1.7-std::abs(z.x-a.x))/1.2);
        if(l.wall>=0&&z.chews&&z.x>l.wall+.2){
            z.stopX=std::max(0.,z.x-l.wall-1.);
            z.stall=std::clamp(w[80],.3,1.25)*l.wallHP*.01/std::max(1.,l.chewing);
        }else if(z.eating){
            const double bite=pool?std::clamp(w[80],.3,1.9):1.35;
            z.stop=std::max(bite,z.stop);
        }
        for(int i=0;i<cells&&z.damage<z.hp;++i){
            const auto& a=board[i];int k=a.kind;
            double sx=i%9+.5,dx=z.x-sx;
            if(k==7||k==8||(k==2&&history.coffee[i]>0)){
                const double fuse=k==2?3.-history.coffee[i]*.01:1.-history.age[i]*.01;
                if(hit(z,i/9,sx,a.y,k,std::max(0.,fuse))>0.)z.damage+=1800.;
            }
            if(i/9!=z.r||claimed[i])continue;
            if((k==6&&z.squashable&&!a.busy&&dx>=z.squashMin)||
               (k==5&&!z.pogo&&!z.pole&&!z.sled&&dx>-.28&&
               (a.armed||z.timeTo(dx-.58)>15.85-history.age[i]*.01))){
                z.damage+=1800.;claimed[i]=true;
            }
        }
        if(z.damage>=z.hp)continue;
        for(int i:shooters)z.projected+=incoming(i,z,spacing,0.);
        z.projected*=std::clamp(w[83],.05,.90);
        // Forecasting error grows with projectile travel time and crowding.
        // Protect existing assets even when eventual damage looks sufficient.
        z.remaining=1.-(z.drive||z.sled?.44:.87)*clamp01(z.projected/std::max(100.,z.hp));
        z.home=z.timeTo(z.x-.15);
        z.front=l.last>=0?z.timeTo(z.x-l.last-1.):z.home;
        if(l.starFront>=0&&z.x>l.starFront+.2)
            z.front=std::min(z.front,z.timeTo(z.x-l.starFront-.95)+3.);
        const double caution=std::clamp(w[81],.45,1.6);
        double u=1./(1.+std::pow(z.home/(9.*caution),2.));
        double m=1./(1.+std::pow(z.front/(8.*caution),2.));
        const double factor=1.+w[82]*z.speedRisk+.5*z.sled;
        z.risk=std::max(.01,(.06+w[84]*u+w[85]*m)*factor)*z.remaining;
        l.pressure+=z.risk;
        if(z.launch)z.risk+=.32;
        z.weight=z.remaining*std::min(2.,(z.hp-z.damage)/600.);
        worst=std::max(worst,z.risk);pressure+=z.risk;mass+=1.;
        earliest=std::min(earliest,std::min(z.home,z.front+3.));
    }
    const double capacity=2.*active+2.;
    const double flowers=n[0],net=clamp01(flowers/capacity),cash=clamp01(sun/350.);
    // The first payout is earlier than the steady-state cycle. Estimate
    // its premium from observed age without consulting a plant's timer.
    const double income=2.65+(flowers+.46*firstCycle)*std::clamp(w[86],.55,1.3);
    const double rush=clamp01(pressure/3.),waitCost=std::max(.11,w[87]+w[88]*clamp01(worst)-.15*net);
    const double safety=clamp01(earliest/18.);
    const double reserve=w[90]*net+w[91]*clamp01(mass/4.);
    double hold=0.;
    for(int i=0;i<cells;++i){
        const int r=i/9,c=i%9;
        if(b.mPlantRow[r]==PlantRowType::PLANTROW_DIRT||b.IsIceAt(c,r))continue;
        const Slot& slot=board[i];
        const Lane& lane=lanes[r];
        const bool bean=(slot.kind==2||slot.kind==4)&&slot.asleep&&
            !slot.bean&&!history.coffee[i]&&b.CanPlantAt(c,r,kSeeds[3])==PlantingReason::PLANTING_OK;
        const bool water=pool&&b.IsPoolSquare(c,r);
        const bool lift=slot.kind>=0&&!bean,setup=water&&!slot.pad;
        if(lift){
            if(setup||slot.kind!=0||!Legal(b,kFirstShovel+i))continue;
        }else if(!bean&&b.CanPlantAt(c,r,kSeeds[setup?1:0])!=PlantingReason::PLANTING_OK)continue;
        const double sx=c+.5,depth=c/8.;
        double danger=0.,crush=0.,attack=0.;
        for(const auto& z:foes)if(z.r==r&&z.x>=sx-.3&&z.remaining>0.){
            const double eta=z.timeTo(z.x-sx-.48);
            danger=std::max(danger,1./(1.+eta/6.));
            attack+=clamp01((3.75-eta)/2.75);
            if(z.drive||z.giant)crush+=clamp01((4.25-eta)/2.5);
        }
        // Count available firing lanes, not hard-coded board coordinates.
        double coverage=0.,relief=0.;
        if(!lift&&!bean)for(int rr=0;rr<6;++rr){
            const auto& target=lanes[rr];
            if(!target.playable)continue;
            const double reach=rays(i,rr,9.3,.16,spacing)/(10.+4.2*target.cover);
            coverage+=reach;
            relief+=reach*clamp01(target.pressure);
        }
        for(int k=0;k<10;++k){
            if((pool&&k==1)||k==3||(bean&&slot.kind!=k)||(water&&k==5))continue;
            const bool mushroom=k==2||k==4;
            if(lift&&(k<6||k>8||sun<cost[k]||cd[k]>.5))continue;
            if(!bean&&!setup&&!lift&&b.CanPlantAt(c,r,kSeeds[k])!=PlantingReason::PLANTING_OK)continue;
            // Price the whole plan including coffee. A pre-planted sleeping
            // mushroom is a sunk cost. The bean itself has a three second fuse.
            const double price=(setup?cost[1]:0.)+(bean?0.:cost[k])+(mushroom?cost[3]:0.);
            const double prep=setup?std::max(cd[1],(cost[1]-sun)/income):0.;
            const double begin=bean?0.:std::max({cd[k],(price-(mushroom?cost[3]:0.)-sun)/income,
                prep+((lift||setup)?.5:0.)});
            const double wait=mushroom?std::max({cd[3],(price-sun)/income,begin+(bean?0.:.5)}):begin;
            if(wait>38.)continue;
            double val=w[k],best=0.,urgent=0.;
            if(k==0){
                // A new producer has a short first cycle, then a much longer
                // payback horizon. Its opportunity cost rises with congestion.
                const double crowded=clamp01((4.-lane.empty)/3.);
                const double payback=clamp01((earliest-wait)/13.)*(1.-net);
                val+=w[10]*flowers+w[11]*lane.flowers+w[12]*depth+w[13]*progress+
                    w[14]*cash+w[15]*danger+w[16]*worst+w[17]*rush+
                    w[18]*std::max(0.,flowers-capacity)+w[19]*(crowded-payback);
                if(pool)val+=w[69]*water;
            }else if(k==star){
                double gain=0.,finish=0.,direct=0.;
                for(const auto& z:foes){
                    if(z.remaining<=0.||!z.ground)continue;
                    const double need=std::max(0.,z.hp-z.damage-z.projected);
                    const double dealt=std::min(need,incoming(i,z,spacing,wait+1.05));
                    if(dealt<=0.)continue;
                    const double share=dealt/std::max(110.,need);
                    gain+=dealt/225.;
                    urgent+=share*z.risk;
                    best=std::max(best,share*z.risk);
                    if(dealt>=need-.01)finish+=z.remaining;
                    const double dx=z.x-sx-z.travel(wait+1.05);
                    const double dy=std::abs((z.r-r)*spacing+.1875);
                    if(z.r!=r)direct+=z.remaining*std::max(clamp01(1.-std::abs(dx)/.75),
                        clamp01(1.-std::abs(dx-1.73205*dy)/1.35));
                }
                val+=w[92]*net+w[93]*coverage+w[94]*std::min(3.,gain+.75*urgent)+
                    .55*std::min(2.,finish)+.65*relief-5.5*danger-.16*n[star];
                if(pool){
                    val+=w[64]*water+w[65]*std::min(2.,direct)+w[66]*relief+
                        w[67]*lane.stars+w[68]*depth+w[70]*cash+w[71]*clamp01((3.-lane.empty)/2.);
                }else val+=.5*std::min(2.,direct)+.8*cash-1.3*depth;
            }else if(k==9){
                if(b.GetLadderAt(c,r))continue;
                double total=0.,stall=0.,protection=0.,heat=0.;
                for(const auto& z:foes){
                    if(z.r!=r||!z.chews||z.remaining<=0.)continue;
                    if(z.x-sx+.2<z.travel(wait))continue;
                    const double eta=z.timeTo(z.x-sx-.5);
                    const double benefit=1./(1.+eta/20.);
                    total+=benefit;best=std::max(best,z.risk);
                    if(c>lane.last)protection+=benefit;
                    stall+=benefit*clamp01((eta-wait+15.)/20.);
                    heat+=z.risk*benefit;
                }
                if(total<=0.)continue;
                val+=w[64]*std::min(2.,total)+w[65]*best+w[66]*std::min(1.,protection)+
                    w[67]*clamp01(lane.wallHP/1300.)+w[68]*std::min(1.,stall)+
                    w[69]*std::min(1.8,heat)+w[70]*std::abs(c-lane.last-1.)+w[71]*net;
            }else if(k==4){
                double cold=0.,fast=0.;
                for(const auto& z:foes){
                    if(!z.canSlow||z.remaining<=0.||z.x-z.travel(wait+3.)<=z.limit)continue;
                    cold+=1.;urgent+=z.risk;
                    best=std::max(best,z.risk);fast+=z.speedRisk;
                }
                if(cold<=0.||pendingIce<4.)continue;
                const double reload=clamp01(std::min({cd[2],cd[7],cd[8]})/14.);
                val+=w[72]*std::min(10.,cold)+w[73]*std::min(5.,urgent)+w[74]*best+
                    w[75]*std::min(3.,fast)+w[76]*reload+w[77]*net+
                    w[78]*clamp01((cd[2]-wait)/8.)+w[79]*danger;
            }else if(k==5||k==6){
                double contact=0.,gain=0.,bulk=0.,extra=0.,main=0.,x0=0.;
                bool locked=false;
                for(const auto& z:foes){
                    if(z.r!=r||z.remaining<=0.)continue;
                    const double dx=z.x-sx-z.travel(wait);
                    double effect=0.,closeness=0.;
                    if(k==5){
                        if(z.pogo||z.pole||z.sled||dx<-.25)continue;
                        const double eta=z.timeTo(z.x-sx-.58)-wait;
                        effect=clamp01((eta-15.7)/1.8)/(1.+std::max(0.,eta-23.)/36.);
                        closeness=1./(1.+std::abs(eta-20.)/8.);
                    }else{
                        if(!z.squashable||dx<z.squashMin||z.x-z.travel(wait+1.8)<=z.limit)continue;
                        const double eta=std::max(0.,z.timeTo(z.x-sx-z.squashMax)-wait);
                        effect=1./(1.+eta*.3);
                        closeness=clamp01(1.-std::abs(dx-.62)*.52);
                    }
                    if(!locked){x0=dx;locked=true;}
                    else if(std::abs(dx-x0)>.65)continue;
                    effect*=z.remaining*std::min(1.,1800./std::max(1.,z.hp-z.damage));
                    contact=std::max(contact,effect*closeness);
                    best=std::max(best,effect*z.risk);main=std::max(main,effect*z.speedRisk);
                    gain=std::max(gain,effect);bulk+=effect*z.weight;
                    extra+=effect;
                }
                if(gain<=0.)continue;
                const int j=k==5?50:57;
                val+=w[j]*gain+w[j+1]*best+w[j+2]*contact+w[j+3]*std::min(2.,bulk)+
                    w[j+4]*std::min(2.,extra-gain)+w[j+5]*main+w[j+6]*net;
            }else{
                double hits=0.,bulk=0.,rows=0.,fast=0.;
                std::array<double,6> covered{};
                const double fuse=wait+(k==2?3.:1.);
                for(const auto& z:foes){
                    if(z.remaining<=0.)continue;
                    double effect=hit(z,r,sx,slot.y,k,fuse);
                    if(effect<=0.)continue;
                    // Only the leader is targetable while the sled is
                    // intact. The other riders do not count as separate hits.
                    if(z.sled)effect*=1.65;
                    effect*=std::min(1.,1800./std::max(1.,z.hp-z.damage));
                    best=std::max(best,effect*z.risk);
                    covered[z.r]=std::max(covered[z.r],effect);
                    hits+=effect*z.remaining;urgent+=effect*z.risk;bulk+=effect*z.weight;
                    fast+=effect*z.speedRisk;
                }
                if(hits<=0.)continue;
                for(double coveredHere:covered)rows+=coveredHere;
                int j=k==2?20:k==7?30:40;
                // Clearing healthy, distant targets can advance the next
                // wave while leaving the mass-damage cards on cooldown.
                const double premature=safety*clamp01(1.-best);
                const double next=k==2?std::min(cd[7],cd[8]):
                    std::min(std::max(cd[2],cd[3]),cd[k==7?8:7]);
                // Price the interval with all three area attacks unavailable.
                // A sweeping hit or urgent rescue can justify that interval.
                const double lockout=clamp01((next-wait)/24.)*
                    (1.-clamp01(best/1.65))*(1.-clamp01(hits/7.));
                const double melt=k==8?clamp01(lane.ice/4.)*clamp01(hits):0.;
                val+=w[j]*std::min(12.,hits)+w[j+1]*rows+w[j+2]*std::min(6.,urgent)+
                    w[j+3]*best+w[j+4]*premature+w[j+5]*std::min(5.,bulk)+
                    w[j+6]*(lockout-.45*melt)+w[j+7]*std::min(2.,fast)+w[j+8]*net+
                    w[j+9]*clamp01(hits/std::max(1.,mass));
            }
            if(mushroom){
                if(bean)val+=w[3];
                const double exposed=std::max(0.,attack-.7)+crush;
                val-=std::max(0.,w[89])*exposed;
                // An uncommitted mushroom can be planted elsewhere. Once
                // planted, account for partial damage and avoid a wasted bean.
                if(bean)val-=clamp01(1.-slot.hp/250.)*attack*2.;
            }
            const double gap=std::max(0.,reserve-(sun+income*wait-price));
            if(k==0||k==star||k==9||k==4)val-=w[95]*gap*.01;
            if(setup)val+=w[1];
            if(lift){
                if(best<.75)continue;
                val-=std::max(8.,w[96]);
            }
            if(k!=0)val-=w[97]*std::max(0.,worst-best);
            val-=waitCost*wait;
            const int first=bean?3:setup?1:k;
            const int action=lift?kFirstShovel+i:1+first*54+i;
            if(lift||(ready[first]&&Legal(b,action))){
                const double late=std::max(0.,wait-(mushroom?4.:2.));
                // Until a multi-card plan is affordable a liquid reserve is
                // preferable to several idle pads or unprotected mushrooms.
                if((setup||(!bean&&mushroom))&&late>0.)
                    hold=std::max(hold,val+w[98]*late);
                s[action]=std::max(s[action],val);
            }else if(!ready[first]&&(cd[first]>0.||cost[first]>sun))
                hold=std::max(hold,val);
        }
    }
    s[0]=hold+w[99];
    return s;
}
} // namespace sunsurge20
