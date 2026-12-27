// Adapted from the RoofSurge / RoofHigh scorer. The two Doom-shroom
// packets have independent cooldowns, but must share a single coffee bean.
// [sun, pot, doom, coffee, ice, imitater-doom, squash, cherry, pepper, tall]
namespace roofshelter20 {
constexpr int cells=54;
struct Memory {
    int tick=-1;double aerial=0.;
    std::array<int,cells> kind{},age{},coffee{};
};
Memory history;
void reset(){history=Memory{};}
struct Target:TVThreat {
    bool giant=false,pogo=false,pole=false,box=false,chews=false,launch=false;
    bool carry=false,throwing=false,imp=false,air=false,ladder=false;
    bool chillable=false,squashable=false;
    double freezeAt=1e6;
    double speedRisk=0.,home=0.,front=0.,weight=0.,stop=0.,stall=0.,stopX=0.;
    double travel(double seconds)const{
        const double frozen=std::clamp(seconds-freezeAt,0.,5.);
        const double flying=air?std::min(.33,seconds):0.;
        double d=3.75*flying+v*std::max(0.,seconds-stop-frozen-flying);
        if(stall>0.&&d>stopX)d=std::max(stopX,d-v*stall);
        return d;
    }
    double timeTo(double dx)const{
        const double flying=air?std::min(.33,std::max(0.,dx)/3.75):0.;
        double t=std::max(0.,dx-3.75*flying)/v+stop+flying+(stall>0.&&dx>stopX?stall:0.);
        return t+(t>freezeAt?5.:0.);
    }
};
struct Lane {
    int flowers=0,last=-1,wall=-1,empty=0;
    double wallHP=0.,chewing=0.;
    int back=9;
    double climb=1e6,cat=0.;
};
struct Slot {
    int kind=-1;
    bool pot=false,bean=false,busy=false,asleep=false;
    double theft=0.;bool covered=false;
    double y=0.,hp=0.;
};
// Vertical displacement along the roof, capped at the flat section.
// Positive values move the zombie rectangle lower on the screen.
double hit(const Target& z,int r,double x,double y,int k,double delay){
    if(std::abs(z.r-r)>(k==2?3:k==7?1:0))return 0.;
    double dx=z.travel(delay);
    if(z.x-dx<=z.limit||z.left-80.*dx>WIDE_BOARD_WIDTH)return 0.;
    if(k==8)return 1.;
    const double dy=20.*(std::clamp(4.5-z.x+dx,0.,4.5)-std::clamp(4.5-z.x,0.,4.5));
    double px=LAWN_XMIN+80.*(x+dx),py=y-dy;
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
    history.tick=b.mMainCounter;history.aerial*=std::exp(-elapsed/13500.);
    const double sun=b.mSunMoney+b.CountSunBeingCollected();
    const double progress=double(b.mCurrentWave)/std::max(1,b.mNumWaves);
    std::array<Slot,cells> board{};
    std::array<Lane,6> lanes{};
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
        // Once transformed, both types are real, sleeping Doom-shrooms.
        if(p->mSeedType==SEED_DOOMSHROOM)k=2;
        if(p->mSeedType==SEED_IMITATER)k=5;
        if(k<0||k>=10)continue;
        Slot& a=board[i];
        Lane& l=lanes[r];
        ++n[k];
        l.back=std::min(l.back,c);
        if(k==1){a.pot=true;continue;}
        if(k==3){a.bean=true;continue;}
        a.kind=k;a.hp=p->mPlantHealth;
        a.busy=p->mState==STATE_SQUASH_DONE_FALLING;
        a.asleep=p->mIsAsleep;
        if(k==0){l.last=std::max(l.last,c);++l.flowers;}
        if(k==9)
            for(int row=std::max(0,r-1);row<=std::min(4,r+1);++row)
                for(int col=std::max(0,c-1);col<=std::min(8,c+1);++col)
                    board[row*9+col].covered=true;
    }
    double pendingIce=1e6,staged=1e6;
    int sleeping=0;
    for(int i=0;i<cells;++i){
        auto& a=board[i];a.y=b.GridToPixelY(i%9,i/9)+40.;
        if(history.kind[i]!=a.kind){history.age[i]=0;history.coffee[i]=0;}
        history.age[i]+=std::min(elapsed,kStep);history.kind[i]=a.kind;
        if(a.bean||history.coffee[i]>0)history.coffee[i]+=std::min(elapsed,kStep);
        if(a.kind==4&&history.coffee[i]>0)pendingIce=std::max(0.,3.-history.coffee[i]*.01);
        if(a.pot&&a.kind<0)++lanes[i/9].empty;
        if(a.kind==5||(a.kind==2&&a.asleep&&!a.bean&&history.coffee[i]==0)){
            ++sleeping;
            staged=std::min(staged,a.kind==5?std::max(.5,3.5-history.age[i]*.01):0.);
        }
    }
    if(std::none_of(ready.begin(),ready.end(),[](bool x){return x;}))return s;
    std::vector<Target> foes;
    foes.reserve(b.mZombies.mSize);
    for(auto z:b.mZombies){
        int r=z->mRow;
        if(r<0||r>=6||!CanBreach(*z))continue;
        const auto type=z->mZombieType;
        const auto phase=z->mZombiePhase;
        if(type==ZOMBIE_BUNGEE){
            if((phase==PHASE_BUNGEE_DIVING||phase==PHASE_BUNGEE_DIVING_SCREAMING)&&
               z->mAltitude<=2596.f&&z->mAltitude>40.f&&z->mTargetCol>=0&&z->mTargetCol<9)
                {
                    auto& location=board[9*r+z->mTargetCol];
                    if(!location.covered)location.theft=(z->mAltitude-40.)/800.;
                    history.aerial=std::max(history.aerial,.58);
                }
            continue;
        }
        const auto rect=z->GetZombieRect();
        if(rect.mX>WIDE_BOARD_WIDTH||!z->EffectedByDamage(127U))continue;
        Target t{};
        t.r=r;t.x=ZombieX(*z);t.limit=tvBreach(*z);t.eating=z->mIsEating;
        t.left=rect.mX;t.right=t.left+rect.mWidth;
        t.top=rect.mY;t.bottom=t.top+rect.mHeight;
        t.giant=type==ZOMBIE_GARGANTUAR||type==ZOMBIE_REDEYE_GARGANTUAR;
        t.carry=t.giant&&z->mHasObject;
        t.throwing=phase==PHASE_GARGANTUAR_THROWING;
        t.imp=type==ZOMBIE_IMP;t.air=phase==PHASE_IMP_GETTING_THROWN;
        t.squashable=phase!=PHASE_POLEVAULTER_IN_VAULT&&z->EffectedByDamage(13U);
        t.ladder=type==ZOMBIE_LADDER&&z->mHasObject;
        t.box=type==ZOMBIE_JACK_IN_THE_BOX;
        t.drive=type==ZOMBIE_CATAPULT;
        t.pogo=type==ZOMBIE_POGO&&z->mHasObject;
        t.pole=phase==PHASE_POLEVAULTER_PRE_VAULT||phase==PHASE_POLEVAULTER_IN_VAULT;
        // Blast damage includes the current helmet, and leaves a healthy giant alive.
        t.hp=std::max(1,z->mBodyHealth-(z->CanLoseBodyParts()?z->mBodyMaxHealth/3-1:0))+
            std::max(0,z->mHelmHealth);
        auto anim=b.mApp->ReanimationTryToGet(z->mBodyReanimID);
        double v=t.pogo||t.drive?ZombieSpeed(*z):
            std::abs(WalkMotion(*z,anim,!z->ZombieNotWalking()).mean)*100./80.;
        if(v<.035)v=.49*ZombieSpeed(*z);
        if(t.pogo)v=(z->IsMovingAtChilledSpeed()?.43:1.)*(.42+.28*clamp01(v));
        if(t.air)v=.21;
        t.v=std::clamp(v,.07,.90);
        t.speedRisk=std::max(clamp01((t.v-.17)/.32),double(t.pogo||t.pole||t.box||t.imp));
        const bool back=type==ZOMBIE_FOOTBALL||type==ZOMBIE_POLEVAULTER||type==ZOMBIE_IMP;
        t.squashMin=t.x-CellX(t.right+20.+(back?60.:0.));
        t.squashMax=t.x-CellX(t.left-25.-(t.eating?110.:70.));
        if(phase==PHASE_POLEVAULTER_PRE_VAULT)t.squashMax=t.x-CellX(t.left+20.);
        t.chews=!t.pogo&&!t.pole&&!t.giant&&!t.drive&&!(type==ZOMBIE_LADDER&&z->mHasObject);
        if((t.pogo||t.pole)&&lanes[r].wall>=0&&t.x>lanes[r].wall+.75)t.chews=true;
        t.launch=phase==PHASE_CATAPULT_LAUNCHING||phase==PHASE_CATAPULT_RELOADING;
        t.canSlow=z->CanBeFrozen()&&!z->IsMovingAtChilledSpeed();
        t.chillable=z->CanBeChilled()&&!z->IsMovingAtChilledSpeed();
        // A firing catapult stays near its current X for successive shots.
        // Its presence endangers the leftmost plant even at long range.
        if(t.drive){lanes[r].cat+=1.;history.aerial=1.;}
        if(t.launch)t.stop=lanes[r].back<9&&board[r*9+lanes[r].back].covered?
            std::clamp(w[80]*36.,8.,50.):12.;
        else if(t.throwing||phase==PHASE_GARGANTUAR_SMASHING)t.stop=.75;
        if(z->mIceTrapCounter>0)t.stop=std::max(2.35,t.stop);
        if(pendingIce<4.&&t.canSlow&&t.x-t.v*pendingIce>t.limit)t.freezeAt=pendingIce;
        if(lanes[r].wall>=0&&t.x>lanes[r].wall+.2){
            if(t.chews)lanes[r].chewing+=1.;
            if(t.ladder||t.drive||t.giant)lanes[r].climb=std::min(lanes[r].climb,
                t.timeTo(t.x-lanes[r].wall-1.)+1.25);
        }
        foes.push_back(t);
    }
    std::sort(foes.begin(),foes.end(),[](const auto& a,const auto& b){return a.left<b.left;});
    std::array<bool,cells> claimed{};
    double worst=0.,pressure=0.,earliest=100.,mass=0.;
    for(auto& z:foes){
        Lane& l=lanes[z.r];
        if(l.wall>=0&&z.chews&&z.x>l.wall+.2){
            z.stopX=std::max(0.,z.x-l.wall-1.);
            z.stall=std::clamp(w[80],.3,1.25)*l.wallHP*.01/std::max(1.,l.chewing);
            z.stall=std::min(z.stall,std::max(0.,l.climb-z.stopX/z.v-z.stop));
        }else if(z.eating)z.stop=std::max(1.35,z.stop);
        for(int i=0;i<cells&&z.damage<z.hp;++i){
            const auto& a=board[i];int k=a.kind;
            double sx=i%9+.5,dx=z.x-sx;
            if(k==7||k==8||(k==2&&history.coffee[i]>0)){
                const double fuse=k==2?3.-history.coffee[i]*.01:1.-history.age[i]*.01;
                if(hit(z,i/9,sx,a.y,k,std::max(0.,fuse))>0.)z.damage+=1800.;
            }
            if(i/9!=z.r||claimed[i])continue;
            if(k==6&&z.squashable&&!a.busy&&dx>=z.squashMin&&dx<=z.squashMax+.75){
                z.damage+=1800.;claimed[i]=true;
            }
        }
        if(z.damage>=z.hp)continue;
        z.remaining=1.;
        z.home=z.timeTo(z.x-.15);
        z.front=l.last>=0?z.timeTo(z.x-l.last-1.):z.home;
        const double caution=std::clamp(w[81],.45,1.6);
        double u=1./(1.+std::pow(z.home/(9.*caution),2.));
        double m=1./(1.+std::pow(z.front/(8.*caution),2.));
        const double factor=1.+w[82]*z.speedRisk+w[83]*z.giant;
        z.risk=std::max(.01,(.06+w[84]*u+w[85]*m)*factor);
        if(z.drive){
            const bool safe=l.back<9&&board[z.r*9+l.back].covered;
            if(!safe)z.risk+=std::max(0.,w[55])*(l.flowers?.85:.38);
            else if(z.launch)z.risk*=.31;
        }
        if(z.imp)z.risk+=.32;
        z.weight=std::min(2.,(z.hp-z.damage)/600.);
        worst=std::max(worst,z.risk);pressure+=z.risk;mass+=1.;
        earliest=std::min(earliest,std::min(z.home,z.front+3.));
    }
    const double flowers=n[0],net=clamp01(flowers/12.),cash=clamp01(sun/350.);
    const double income=2.65+flowers*std::clamp(w[86],.55,1.3);
    const double rush=clamp01(pressure/3.),waitCost=std::max(.11,w[87]+w[88]*clamp01(worst)-.15*net);
    const double safety=clamp01(earliest/18.);
    const double reserve=w[90]*net+w[91]*clamp01(mass/4.);
    // Next usable burst, including a pre-planted copy. Imitater takes
    // about 3.2 s so the 50-tick policy can normally offer coffee at 3.5 s.
    const double doomReady=std::max(cd[3],std::min({staged,cd[2]+.5,cd[5]+3.5}));
    const double burst=std::min({doomReady+2.,cd[7],cd[8]});
    const double horizon=clamp01((b.mNumWaves-b.mCurrentWave)/3.);
    const double stock=clamp01((sun+income*5.-190.)/200.);
    double hold=0.;
    for(int i=0;i<cells;++i){
        const int r=i/9,c=i%9;
        if(b.mPlantRow[r]==PlantRowType::PLANTROW_DIRT||b.IsIceAt(c,r))continue;
        const Slot& slot=board[i];
        const Lane& lane=lanes[r];
        const bool morph=slot.kind==5;
        const bool bean=morph||((slot.kind==2||slot.kind==4)&&slot.asleep&&
            !slot.bean&&!history.coffee[i]&&b.CanPlantAt(c,r,kSeeds[3])==PlantingReason::PLANTING_OK);
        const bool lift=slot.kind>=0&&!bean,setup=!slot.pot;
        if(lift){
            if(setup||slot.kind!=0||!Legal(b,kFirstShovel+i))continue;
        }else if(!bean&&b.CanPlantAt(c,r,kSeeds[setup?1:0])!=PlantingReason::PLANTING_OK)continue;
        const double sx=c+.5,depth=c/8.;
        double danger=0.,crush=0.,attack=0.,longRisk=0.,block=0.;
        for(const auto& z:foes)if(z.r==r&&z.x>=sx-.3&&z.remaining>0.){
            const double eta=z.timeTo(z.x-sx-.48);
            danger=std::max(danger,1./(1.+eta/6.));
            attack+=clamp01((3.75-eta)/2.75);
            if(z.drive||z.giant)crush+=clamp01((4.25-eta)/2.5);
            if(!z.pogo&&!z.pole)longRisk+=clamp01((6.8-eta)/4.);
            if(!z.pogo&&!z.pole&&!z.drive&&z.x>=sx+.05)
                block=std::max(block,z.risk*clamp01(1.-eta/4.));
        }
        if(setup&&ready[1]&&Legal(b,1+54+i)){
            // A free pot can absorb a bite or reduce a future combo by one
            // decision. Avoid filling the board with them on low income.
            s[1+54+i]=w[1]+w[92]*cash+w[93]*net+w[94]*lane.empty-
                1.85*std::abs(c-lane.last-1.)-3.1*danger+
                (1.25+2.8*clamp01(burst/12.))*std::min(1.7,block);
        }
        for(int k=0;k<10;++k){
            if(k==1||k==3||(bean&&slot.kind!=k))continue;
            const bool doom=k==2||k==5;
            const bool mushroom=doom||k==4;
            if(lift&&(k<6||k>8||sun<cost[k]||cd[k]>.5))continue;
            if(!bean&&!setup&&!lift&&b.CanPlantAt(c,r,kSeeds[k==5?2:k])!=PlantingReason::PLANTING_OK)continue;
            // Price the whole plan including coffee. A pre-planted sleeping
            // mushroom is a sunk cost. The bean itself has a three second fuse.
            const double price=(setup?cost[1]:0.)+(bean?0.:cost[k])+(mushroom?cost[3]:0.);
            const double prep=setup?std::max(cd[1],(cost[1]-sun)/income):0.;
            const double begin=bean?0.:std::max({cd[k],(price-(mushroom?cost[3]:0.)-sun)/income,
                prep+((lift||setup)?.5:0.)});
            const double toBean=morph?std::max(.5,3.5-history.age[i]*.01):bean?0.:k==5?3.5:.5;
            const double wait=mushroom?std::max({cd[3],(price-sun)/income,begin+toBean}):begin;
            if(wait>38.)continue;
            double val=w[k],best=0.,urgent=0.;
            if(k==0){
                val+=w[10]*flowers+w[11]*lane.flowers+w[12]*depth+w[13]*progress+
                    w[14]*cash+w[15]*danger+w[16]*worst+w[17]*rush+
                    w[18]*std::max(0.,flowers-12.)+w[19]*clamp01(1.-lane.empty);
                // Preserve an inexpensive pot as a target for the next
                // volley when the leftmost plants are under aerial attack.
                if(lane.cat>0.&&c<=lane.back&&!slot.covered)val-=w[55]*1.5*clamp01(lane.cat);
            }else if(k==9){
                double battery=0.,debt=0.,asset=0.,overlap=0.,saved=0.;
                for(int row=std::max(0,r-1);row<=std::min(4,r+1);++row){
                    const auto& l=lanes[row];
                    for(int col=std::max(0,c-1);col<=std::min(8,c+1);++col){
                        const auto& tile=board[row*9+col];
                        if(tile.covered){overlap+=.16;continue;}
                        const double value=tile.kind==0?1.:tile.kind==2||tile.kind==5?1.6:tile.pot?.33:.0;
                        asset+=value;
                        if(tile.theft>wait+.05)debt+=value;
                        if(l.back==col){
                            battery+=std::min(l.cat,1.5)*(.8+.35*value);
                            saved+=1.;
                        }
                    }
                }
                if(saved<.1&&debt<=0.)continue;
                best=clamp01(battery+debt);
                val+=w[64]*std::min(2.,battery)+w[65]*clamp01(asset/4.)+
                    w[66]*std::min(2.,debt)+w[67]*(overlap+.3*n[9])+
                    w[68]*history.aerial*clamp01(saved/2.)+w[69]*clamp01(saved/3.)+
                    w[70]*(danger+depth)+w[71]*net-w[54]*crush;
            }else if(k==4){
                double cold=0.,fast=0.;
                for(const auto& z:foes){
                    if(!z.chillable||z.remaining<=0.||z.x-z.travel(wait+3.)<=z.limit)continue;
                    const double partial=z.canSlow?1.:.46;
                    cold+=partial;urgent+=partial*z.risk;
                    best=std::max(best,partial*z.risk);fast+=partial*z.speedRisk;
                }
                if(cold<=0.||pendingIce<4.)continue;
                const double reload=clamp01((burst-wait)/14.);
                val+=w[72]*std::min(10.,cold)+w[73]*std::min(5.,urgent)+w[74]*best+
                    w[75]*std::min(3.,fast)+w[76]*reload+w[77]*net+
                    w[78]*clamp01((doomReady-wait)/8.)+w[79]*danger;
                // Freezing for time is less useful when it monopolises
                // coffee needed by a fully prepared area clear.
                val-=w[52]*clamp01(sleeping)*clamp01(1.-best/1.5)*(1.-reload);
            }else if(k==6){
                double contact=0.,gain=0.,bulk=0.,extra=0.,main=0.,x0=0.;
                bool locked=false;
                for(const auto& z:foes){
                    if(z.r!=r||z.remaining<=0.)continue;
                    const double dx=z.x-sx-z.travel(wait);
                    double effect=0.,closeness=0.;
                    if(!z.squashable||dx<z.squashMin||z.x-z.travel(wait+1.8)<=z.limit)continue;
                    const double eta=std::max(0.,z.timeTo(z.x-sx-z.squashMax)-wait);
                    effect=1./(1.+eta*.3);
                    closeness=1./(1.+std::abs(dx-.62)*.52);
                    if(!locked){x0=dx;locked=true;}
                    else if(std::abs(dx-x0)>.65)continue;
                    effect*=std::min(1.,1800./std::max(1.,z.hp-z.damage));
                    if(z.giant&&z.hp-z.damage<=1800.)effect*=1.35;
                    contact=std::max(contact,effect*closeness);
                    best=std::max(best,effect*z.risk);main=std::max(main,effect*z.speedRisk);
                    gain=std::max(gain,effect);bulk+=effect*z.weight;
                    extra+=effect;
                }
                if(gain<=0.)continue;
                const int j=57;
                val+=w[j]*gain+w[j+1]*best+w[j+2]*contact+w[j+3]*std::min(2.,bulk)+
                    w[j+4]*std::min(2.,extra-gain)+w[j+5]*main+w[j+6]*net;
            }else{
                double hits=0.,bulk=0.,giant=0.,rows=0.,fast=0.;
                std::array<double,6> covered{};
                const double fuse=wait+(doom?3.:1.);
                const double backup=doom?std::min(cd[7],cd[8]):
                    std::min(doomReady+2.,cd[k==7?8:7]);
                for(const auto& z:foes){
                    if(z.remaining<=0.)continue;
                    double effect=hit(z,r,sx,slot.y,doom?2:k,fuse);
                    if(effect<=0.)continue;
                    if(z.giant){
                        const double left=z.hp-z.damage;
                        // First hit on a loaded giant may launch an imp.
                        // A second blast or a reachable squash may finish
                        // it quickly. Another sleeping Doom still needs
                        // the shared bean after its full cooldown.
                        const bool toss=z.carry&&z.x-z.travel(fuse)>CellX(460.);
                        const double potETA=lanes[z.r].empty>0?.5:std::max(.5,cd[1])+.5;
                        const double assist=std::min(backup+1.,std::max(cd[6],potETA)+1.8);
                        const double paired=clamp01((fuse+3.-assist)/3.)*
                            clamp01((sun+income*fuse-price)/90.);
                        giant+=effect*(left<=1800.?1.4+.55*z.throwing:
                            .48+.75*paired-(toss?.45:0.)*(1.-paired));
                    }
                    effect*=std::min(1.,1800./std::max(1.,z.hp-z.damage));
                    best=std::max(best,effect*z.risk);
                    covered[z.r]=std::max(covered[z.r],effect);
                    hits+=effect;urgent+=effect*z.risk;bulk+=effect*z.weight;
                    fast+=effect*z.speedRisk;
                }
                if(hits<=0.){
                    if(k!=5||bean)continue;
                }
                for(double coveredHere:covered)rows+=coveredHere;
                int j=doom?20:k==7?30:40;
                // Clearing healthy, distant targets can advance the next
                // wave while leaving the mass-damage cards on cooldown.
                double premature=safety*clamp01(1.-best);
                val+=w[j]*std::min(12.,hits)+w[j+1]*rows+w[j+2]*std::min(6.,urgent)+
                    w[j+3]*best+w[j+4]*premature+w[j+5]*std::min(5.,bulk)+
                    w[j+6]*giant+w[j+7]*std::min(2.,fast)+w[j+8]*net+
                    w[j+9]*clamp01(hits/std::max(1.,mass));
                const double scarce=clamp01((backup-wait)/20.)*net*horizon*
                    (1.-clamp01(best/1.5))*(1.-clamp01(hits/8.));
                val-=w[53]*scarce;
                if(doom&&!bean){
                    val-=w[52]*std::min(2,sleeping)*clamp01(1.-best/2.);
                    if(k==5){
                        // An early copy can be left asleep. Rank the
                        // uncommitted reserve separately from firing now.
                        // This starts its independent cooldown while the
                        // regular, faster packet remains available.
                        const double boardCenter=1./(1.+.6*std::abs(r-2.)+.22*std::abs(c-4.5));
                        const double future=net*horizon*stock*boardCenter;
                        const double value=w[51]*future-w[52]*(sleeping+.62)-
                            w[54]*(longRisk+slot.theft)-waitCost*begin-
                            w[97]*worst-w[95]*clamp01((reserve+price-sun)/160.);
                        val+=w[50]*clamp01((cd[3]+earliest-3.)/8.)-
                            w[54]*longRisk;
                        // Both plans require the same first purchase.
                        if(value>val-waitCost*wait){
                            const int card=setup?1:5;
                            const int act=1+card*54+i;
                            if(ready[card]&&Legal(b,act)){
                                if(!setup||begin<1.5)s[act]=std::max(s[act],value);
                                else hold=std::max(hold,value);
                            }
                        }
                    }
                }
                if(giant>0.)val+=w[56]*std::min(2.,giant)*clamp01((2.-best)/2.);
            }
            if(mushroom){
                if(bean)val+=w[3];
                val-=w[54]*slot.theft;
                const double exposed=std::max(0.,attack-.7)+crush;
                val-=std::max(0.,w[89])*exposed;
                // An uncommitted mushroom can be planted elsewhere. Once
                // planted, account for partial damage and avoid a wasted bean.
                if(bean)val-=clamp01(1.-slot.hp/250.)*attack*2.;
            }
            const double gap=std::max(0.,reserve-(sun+income*wait-price));
            if(k==0||k==9||k==4)val-=w[95]*gap*.01;
            if(setup)val+=w[1];
            if(lift){
                if(best<.72)continue;
                val-=std::max(8.,w[96]);
            }
            if(k!=0)val-=w[97]*std::max(0.,worst-best);
            val-=waitCost*wait;
            const int first=bean?3:setup?1:k;
            const int action=lift?kFirstShovel+i:1+first*54+i;
            if(morph){
                // Until the visible transformation completes, even a
                // ready bean is illegal. Only its waiting bid can compete.
                hold=std::max(hold,val);
                continue;
            }
            if(lift||(ready[first]&&Legal(b,action))){
                const double late=std::max(0.,wait-(mushroom?4.:2.));
                // Until a multi-card plan is affordable a liquid reserve is
                // preferable to several idle pots or unprotected mushrooms.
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
} // namespace roofshelter20
