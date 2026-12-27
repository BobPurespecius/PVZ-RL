// Sunflower, pot, doom-shroom, coffee bean, ice-shroom, mine, squash,
// cherry, jalapeno, wall-nut. Estimate costs and casualties of complete
// purchase sequences, but execute just one legal action before observing again.
namespace classicroof {
constexpr int cells=54;
struct Memory {
    int tick=-1;
    std::array<int,cells> kind{},age{},coffee{};
};
Memory history;
void reset(){history=Memory{};}
struct Target:TVThreat {
    bool giant=false,pogo=false,pole=false,box=false,chews=false,launch=false;
    double speedRisk=0.,home=0.,front=0.,weight=0.,stop=0.,stall=0.,stopX=0.;
    double travel(double seconds)const{
        double d=v*std::max(0.,seconds-stop);
        if(stall>0.&&d>stopX)d=std::max(stopX,d-v*stall);
        return d;
    }
    double timeTo(double dx)const{
        return std::max(0.,dx)/v+stop+(stall>0.&&dx>stopX?stall:0.);
    }
};
struct Lane {
    int flowers=0,last=-1,wall=-1,empty=0;
    double wallHP=0.,chewing=0.;
};
struct Slot {
    int kind=-1;
    bool pot=false,bean=false,armed=false,asleep=false;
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
    history.tick=b.mMainCounter;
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
        if(k<0||k>=10)continue;
        Slot& a=board[i];
        Lane& l=lanes[r];
        ++n[k];
        if(k==1){a.pot=true;continue;}
        if(k==3){a.bean=true;continue;}
        a.kind=k;a.hp=p->mPlantHealth;
        a.armed=p->mState==STATE_POTATO_ARMED;
        a.asleep=p->mIsAsleep;
        if(k==0){l.last=std::max(l.last,c);++l.flowers;}
#ifndef PVZ_FLOW
        if(k==9&&c>l.wall&&!b.GetLadderAt(c,r)){l.wall=c;l.wallHP=a.hp;}
#endif
    }
    double pendingIce=1e6;
    for(int i=0;i<cells;++i){
        auto& a=board[i];a.y=b.GridToPixelY(i%9,i/9)+40.;
        if(history.kind[i]!=a.kind){history.age[i]=0;history.coffee[i]=0;}
        history.age[i]+=std::min(elapsed,kStep);history.kind[i]=a.kind;
        if(a.bean||history.coffee[i]>0)history.coffee[i]+=std::min(elapsed,kStep);
        if(a.kind==4&&history.coffee[i]>0)pendingIce=std::max(0.,3.-history.coffee[i]*.01);
        if(a.pot&&a.kind<0)++lanes[i/9].empty;
    }
    if(std::none_of(ready.begin(),ready.end(),[](bool x){return x;}))return s;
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
        t.v=std::clamp(v,.045,.90);
        t.speedRisk=std::max(clamp01((t.v-.17)/.32),double(t.pogo||t.pole||t.box));
        const bool back=type==ZOMBIE_FOOTBALL||type==ZOMBIE_POLEVAULTER||type==ZOMBIE_IMP;
        t.squashMin=t.x-CellX(t.right+20.+(back?60.:0.));
        t.squashMax=t.x-CellX(t.left-25.-(t.eating?110.:70.));
        if(phase==PHASE_POLEVAULTER_PRE_VAULT)t.squashMax=t.x-CellX(t.left+20.);
        t.chews=!t.pogo&&!t.pole&&!t.giant&&!t.drive&&!(type==ZOMBIE_LADDER&&z->mHasObject);
#ifdef PVZ_HIGH_BARRIER
        if((t.pogo||t.pole)&&lanes[r].wall>=0&&t.x>lanes[r].wall+.75)t.chews=true;
#endif
        t.launch=phase==PHASE_CATAPULT_LAUNCHING||phase==PHASE_CATAPULT_RELOADING;
        t.canSlow=z->CanBeFrozen()&&!z->IsMovingAtChilledSpeed();
        // Only use visible immobilization, never the remaining random duration.
        if(t.launch)t.stop=3.;
        if(z->mIceTrapCounter>0)t.stop=2.35;
        if(pendingIce<4.&&t.canSlow&&t.x-t.v*pendingIce>t.limit)t.stop+=5.;
        if(t.chews&&lanes[r].wall>=0&&t.x>lanes[r].wall+.2)lanes[r].chewing+=1.;
        foes.push_back(t);
    }
    std::sort(foes.begin(),foes.end(),[](const auto& a,const auto& b){return a.left<b.left;});
    std::array<bool,cells> claimed{};
    double worst=0.,pressure=0.,earliest=100.,mass=0.;
#ifdef PVZ_FLOW
    // Allocate a finite number of throws. A throw hits one target directly.
    // Secondary splash is discounted for distance, crowding and uncertain timing.
    std::array<double,cells> available{};
    std::array<int,6> melons{};
    for(int i=0;i<cells;++i)if(board[i].kind==9)++melons[i/9];
    const double accuracy=std::clamp(w[80],.35,.98);
#endif
    for(auto& z:foes){
        Lane& l=lanes[z.r];
        if(l.wall>=0&&z.chews&&z.x>l.wall+.2){
            z.stopX=std::max(0.,z.x-l.wall-1.);
            z.stall=std::clamp(w[80],.3,1.25)*l.wallHP*.01/std::max(1.,l.chewing);
        }else if(z.eating)z.stop=std::max(1.35,z.stop);
        for(int i=0;i<cells&&z.damage<z.hp;++i){
            const auto& a=board[i];int k=a.kind;
            double sx=i%9+.5,dx=z.x-sx;
            if(k==7||k==8||(k==2&&history.coffee[i]>0)){
                const double fuse=k==2?3.-history.coffee[i]*.01:1.-history.age[i]*.01;
                if(hit(z,i/9,sx,a.y,k,std::max(0.,fuse))>0.)z.damage+=1800.;
            }
            if(i/9!=z.r||claimed[i])continue;
            if((k==6&&dx>=z.squashMin)||(k==5&&!z.pogo&&!z.pole&&dx>-.28&&
               (a.armed||z.timeTo(dx-.58)>15.85-history.age[i]*.01))){
                z.damage+=1800.;claimed[i]=true;
            }
        }
        if(z.damage>=z.hp)continue;
#ifdef PVZ_FLOW
        for(int c=0;c<9&&z.damage<z.hp;++c){
            const int i=z.r*9+c;
            if(board[i].kind!=9||z.x<=c+.65)continue;
            const double end=z.timeTo(z.x-c-.65)-1.8;
            double throws=std::min(std::max(0.,(end-available[i])/2.93),(z.hp-z.damage)/(80.*accuracy));
            if(throws<=0.)continue;
            available[i]+=throws*2.93;
            z.damage+=throws*80.*accuracy;
            for(auto& secondary:foes){
                if(&secondary==&z||secondary.left<z.left||std::abs(secondary.r-z.r)>1)continue;
                const double close=clamp01((1.18-std::abs(z.x-secondary.x))/.9);
                secondary.damage+=close*throws*26.*accuracy;
            }
        }
        if(z.damage>=z.hp-.01)continue;
        z.remaining=clamp01((z.hp-z.damage)/std::max(50.,z.hp));
#else
        z.remaining=1.;
#endif
        z.home=z.timeTo(z.x-.15);
        z.front=l.last>=0?z.timeTo(z.x-l.last-1.):z.home;
        const double caution=std::clamp(w[81],.45,1.6);
        double u=1./(1.+std::pow(z.home/(9.*caution),2.));
        double m=1./(1.+std::pow(z.front/(8.*caution),2.));
        const double factor=1.+w[82]*z.speedRisk+w[83]*z.giant;
        z.risk=std::max(.01,(.06+w[84]*u+w[85]*m)*factor);
#ifdef PVZ_FLOW
        z.risk*=.50+.50*z.remaining;
#endif
        if(z.launch)z.risk+=.32;
        z.weight=std::min(2.,(z.hp-z.damage)/600.);
        worst=std::max(worst,z.risk);pressure+=z.risk;mass+=1.;
        earliest=std::min(earliest,std::min(z.home,z.front+3.));
    }
    const double flowers=n[0],net=clamp01(flowers/12.),cash=clamp01(sun/350.);
    const double income=2.65+flowers*std::clamp(w[86],.55,1.3);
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
        const bool lift=slot.kind>=0&&!bean,setup=!slot.pot;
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
        if(setup&&ready[1]&&Legal(b,1+54+i)){
            // A free pot can absorb a bite or reduce a future combo by one
            // decision. Avoid filling the board with them on low income.
            s[1+54+i]=w[1]+w[92]*cash+w[93]*net+w[94]*lane.empty-
                2.2*std::abs(c-lane.last-1.)-3.5*danger;
        }
        for(int k=0;k<10;++k){
            if(k==1||k==3||(bean&&slot.kind!=k))continue;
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
                val+=w[10]*flowers+w[11]*lane.flowers+w[12]*depth+w[13]*progress+
                    w[14]*cash+w[15]*danger+w[16]*worst+w[17]*rush+
                    w[18]*std::max(0.,flowers-12.)+w[19]*clamp01(1.-lane.empty);
            }else if(k==9){
#ifdef PVZ_FLOW
                // The value of buying an enduring attacker includes its coverage
                // during overlapping bomb cooldowns, even on a currently quiet row.
                double direct=0.,splash=0.,neighbors=0.,spent=wait+1.8;
                for(const auto& z:foes){
                    if(z.remaining<=0.||z.x<sx+.4)continue;
                    const double window=z.timeTo(z.x-sx-.15)-spent;
                    if(window<=0.)continue;
                    if(z.r==r){
                        double damage=std::min(z.hp-z.damage,80.*accuracy*window/2.93);
                        if(damage<=0.)continue;
                        spent+=2.93*damage/(80.*accuracy);
                        double cleared=damage/std::max(80.,z.hp-z.damage);
                        best=std::max(best,z.risk*cleared);
                        direct+=damage/300.;
                        for(const auto& pack:foes)if(&pack!=&z&&std::abs(pack.r-r)<=1&&pack.remaining>0.)
                            splash+=clamp01((1.16-std::abs(z.x-pack.x))/.85)*cleared;
                    }else if(std::abs(z.r-r)==1)neighbors+=.35*z.remaining;
                }
                const double gap=clamp01(std::min({cd[2],cd[7],cd[8]})/16.);
                val+=w[64]*std::min(2.,direct)+w[65]*best+w[66]*std::min(2.,splash+.5*neighbors)+
                    w[67]*melons[r]+w[68]*clamp01((sun+income*wait-price)/300.)+
                    w[69]*(gap+.7*net)+w[70]*depth+w[71]*danger;
#else
                if(b.GetLadderAt(c,r))continue;
                double total=0.,stall=0.,protection=0.,heat=0.;
#ifdef PVZ_HIGH_BARRIER
                double leap=0.,ladder=0.;
#endif
                for(const auto& z:foes){
#ifdef PVZ_HIGH_BARRIER
                    if(z.r!=r||z.remaining<=0.)continue;
                    const bool vault=z.pogo||z.pole;
                    if(!z.chews&&!vault){if(!z.drive&&!z.giant)ladder+=z.remaining;continue;}
                    if(vault&&z.x-sx<.68+z.travel(wait))continue;
                    if(vault)leap+=z.remaining/(1.+std::abs((z.x-sx)-2.2)*.2);
#else
                    if(z.r!=r||!z.chews||z.remaining<=0.)continue;
#endif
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
#ifdef PVZ_HIGH_BARRIER
                val+=w[66]*(std::min(2.,leap)-.6*ladder)+w[68]*(cash-.5*clamp01(attack));
#endif
#endif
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
                        if(z.pogo||z.pole||dx<-.25)continue;
                        const double eta=z.timeTo(z.x-sx-.58)-wait;
                        effect=clamp01((eta-15.7)/1.8)/(1.+std::max(0.,eta-23.)/36.);
                        closeness=1./(1.+std::abs(eta-20.)/8.);
                    }else{
                        if(dx<z.squashMin)continue;
                        const double eta=std::max(0.,z.timeTo(z.x-sx-z.squashMax)-wait);
                        effect=1./(1.+eta*.3);
                        closeness=clamp01(1.-std::abs(dx-.62)*.52);
                    }
                    if(!locked){x0=dx;locked=true;}
                    else if(std::abs(dx-x0)>.65)continue;
                    effect*=std::min(1.,1800./std::max(1.,z.hp-z.damage));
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
                double hits=0.,bulk=0.,giant=0.,rows=0.,fast=0.;
                std::array<double,6> covered{};
                const double fuse=wait+(k==2?3.:1.);
                for(const auto& z:foes){
                    if(z.remaining<=0.)continue;
                    double effect=hit(z,r,sx,slot.y,k,fuse);
                    if(effect<=0.)continue;
                    if(z.giant)giant+=effect;
                    effect*=std::min(1.,1800./std::max(1.,z.hp-z.damage));
                    best=std::max(best,effect*z.risk);
                    covered[z.r]=std::max(covered[z.r],effect);
                    hits+=effect;urgent+=effect*z.risk;bulk+=effect*z.weight;
                    fast+=effect*z.speedRisk;
                }
                if(hits<=0.)continue;
                for(double coveredHere:covered)rows+=coveredHere;
                int j=k==2?20:k==7?30:40;
                // Clearing healthy, distant targets can advance the next
                // wave while leaving the mass-damage cards on cooldown.
                double premature=safety*clamp01(1.-best);
                val+=w[j]*std::min(12.,hits)+w[j+1]*rows+w[j+2]*std::min(6.,urgent)+
                    w[j+3]*best+w[j+4]*premature+w[j+5]*std::min(5.,bulk)+
                    w[j+6]*giant+w[j+7]*std::min(2.,fast)+w[j+8]*net+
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
            if(k==0||k==9||k==4)val-=w[95]*gap*.01;
            if(setup)val+=w[1];
            if(lift)val-=std::max(5.,w[96]);
            if(k!=0)val-=w[97]*std::max(0.,worst-best);
            val-=waitCost*wait;
            const int first=bean?3:setup?1:k;
            const int action=lift?kFirstShovel+i:1+first*54+i;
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
} // namespace classicroof
