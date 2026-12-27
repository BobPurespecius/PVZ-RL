// Sun, pot, doom, coffee, ice, winter, squash, cherry, copy-doom, melon.
namespace roofsites20 {
namespace damage {
int PlantKind(SeedType seed){
    const auto kind=seed==SEED_WINTERMELON?SEED_MELONPULT:seed;
    const auto found=std::find(kSeeds.begin(),kSeeds.end(),kind);
    return found==kSeeds.end()?-1:int(found-kSeeds.begin());
}
namespace roofcover20 {
constexpr int cells=54;
struct Memory {
    int tick=-1;
    double airRaid=0.,speed=0.;
    std::array<int,cells> kind{},age{},coffee{};
};
Memory history;
void reset(){history=Memory{};}
struct Target:TVThreat {
    bool giant=false,pogo=false,pole=false,box=false,launch=false,throwing=false;
    bool imp=false,air=false,squashable=false,chillable=false,carry=false;
    double speedRisk=0.,home=0.,front=0.,weight=0.,stop=0.,freezeAt=1e6;
    double catchAt=1e6,projected=0.,exposed=0.,duration=5.;bool cold=false;
    double travel(double seconds)const{
        const double freeze=std::clamp(seconds-freezeAt,0.,duration);
        const double flying=air?std::min(.33,seconds):0.;
        return 3.75*flying+v*std::max(0.,seconds-stop-freeze-flying);
    }
    double timeTo(double dx)const{
        const double flying=air?std::min(.33,std::max(0.,dx)/3.75):0.;
        const double t=std::max(0.,dx-3.75*flying)/v+stop+flying;
        return t+(t>freezeAt?duration:0.);
    }
};
struct Lane {
    int flowers=0,last=-1,back=9,empty=0,melons=0;
    double pressure=0.,cats=0.,rush=0.,urgent=0.,contact=1e4;
};
struct Slot {
    int kind=-1;
    bool pot=false,bean=false,busy=false,asleep=false,covered=false;
    double y=0.,hp=0.,bungee=0.,value=0.;
};
template<class F> void around(int i,F fn){
    for(int r=std::max(0,i/9-1);r<=std::min(4,i/9+1);++r)
        for(int c=std::max(0,i%9-1);c<=std::min(8,i%9+1);++c)fn(r*9+c);
}
// Vertical displacement along the roof, capped at the flat section.
// Positive values move the zombie rectangle lower on the screen.
double hit(const Target& z,int r,double x,double y,int k,double delay){
    if(std::abs(z.r-r)>(k==2?3:k==7?1:0))return 0.;
    double dx=z.travel(delay);
    if(z.x-dx<=z.limit||z.left-80.*dx>WIDE_BOARD_WIDTH)return 0.;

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
    history.airRaid*=std::exp(-elapsed/10500.);
    history.speed*=std::exp(-elapsed/4800.);
    const double sun=b.mSunMoney+b.CountSunBeingCollected();
    const double progress=double(b.mCurrentWave)/std::max(1,b.mNumWaves);
    std::array<Slot,cells> board{};
    std::array<Lane,6> lanes{};
    std::array<double,10> cd{},cost{},n{};
    std::array<bool,10> ready{};
    for(int k=0;k<10;++k){
        auto& card=b.mSeedBank->mSeedPackets[k];
        cost[k]=b.GetCurrentPlantCost(card.mPacketType,card.mImitaterType);
        cd[k]=std::ceil(CoolingTicks(card)/double(kStep))*.5;
        ready[k]=card.CanPickUp();
    }
    for(auto p:b.mPlants){
        if(p->NotOnGround()||p->mRow<0||p->mRow>=6||p->mPlantCol<0||p->mPlantCol>=9)continue;
        int r=p->mRow,c=p->mPlantCol,i=r*9+c,k=PlantKind(p->mSeedType);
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
        if(k==0||k==9)l.last=std::max(l.last,c);
        l.flowers+=k==0;l.melons+=k==9;
        a.value=k==9?2.6:k==0?1.:0.;

    }
    double pendingIce=1e6,fresh=0.,staged=1e6;int asleep=0;
    for(int i=0;i<cells;++i){
        auto& a=board[i];a.y=b.GridToPixelY(i%9,i/9)+40.;
        if(history.kind[i]!=a.kind){history.age[i]=0;history.coffee[i]=0;}
        history.age[i]+=std::min(elapsed,kStep);history.kind[i]=a.kind;
        if(a.bean||history.coffee[i]>0)history.coffee[i]+=std::min(elapsed,kStep);
        if(a.kind==4&&history.coffee[i]>0)pendingIce=std::max(0.,3.-history.coffee[i]*.01);

        if(a.pot&&a.kind<0)++lanes[i/9].empty;
        if(a.kind==8||(a.kind==2&&a.asleep&&!a.bean&&history.coffee[i]==0)){
            ++asleep;
            staged=std::min(staged,a.kind==8?std::max(.5,3.5-history.age[i]*.01):0.);
        }
        if(a.kind==0)fresh+=clamp01((1250.-history.age[i])/950.);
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
            // Bungee crosshairs are visible during descent. Umbrellas
            // must be in place before the final 40 pixel contact check.
            if((phase==PHASE_BUNGEE_DIVING||phase==PHASE_BUNGEE_DIVING_SCREAMING)&&
               z->mAltitude<=2596.f&&z->mAltitude>40.f&&z->mTargetCol>=0&&z->mTargetCol<9){
                board[r*9+z->mTargetCol].bungee=(z->mAltitude-40.)/800.;
                history.airRaid=std::max(history.airRaid,.65);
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
        t.imp=type==ZOMBIE_IMP;
        t.air=phase==PHASE_IMP_GETTING_THROWN;
        t.squashable=phase!=PHASE_POLEVAULTER_IN_VAULT&&z->EffectedByDamage(13U);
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
        // A pogo's 0.8 s high bounce has zero horizontal speed but is
        // followed by a forward bounce. Do not extrapolate a stationary pose.
        if(t.pogo)v=(z->IsMovingAtChilledSpeed()?.43:1.)*(.42+.28*clamp01(v));
        if(t.air)v=.21;
        t.v=std::clamp(v,.07,.90);
        t.speedRisk=std::max(clamp01((t.v-.17)/.32),double(t.pogo||t.pole||t.box||t.imp));
        if(!t.drive)history.speed=std::max(history.speed,t.speedRisk);
        const bool back=type==ZOMBIE_FOOTBALL||type==ZOMBIE_POLEVAULTER||type==ZOMBIE_IMP;
        t.squashMin=t.x-CellX(t.right+20.+(back?60.:0.));
        t.squashMax=t.x-CellX(t.left-25.-(t.eating?110.:70.));
        if(phase==PHASE_POLEVAULTER_PRE_VAULT)t.squashMax=t.x-CellX(t.left+20.);
        t.launch=phase==PHASE_CATAPULT_LAUNCHING||phase==PHASE_CATAPULT_RELOADING;
        t.canSlow=z->CanBeFrozen();
        t.cold=z->IsMovingAtChilledSpeed()||z->mIceTrapCounter>0;
        t.duration=t.cold?3.5:5.;
        t.chillable=t.canSlow||z->CanBeChilled();
        // The catapult selects the leftmost eligible plant, including pots.
        // Its regular volley interval is 3 s, each unblocked hit costs 75 HP.
        auto& line=lanes[r];
        if(t.drive){
            history.airRaid=1.;
            if(line.back<9&&z->mX>=b.GridToPixelX(line.back,r)+100){
                const auto& rear=board[r*9+line.back];
                t.exposed=rear.covered?0.:.62+.46*rear.value;
                line.cats+=t.launch?1.:.72;
            }
        }
        if(t.launch)t.stop=12.;
        else if(t.throwing)t.stop=.85;
        else if(phase==PHASE_GARGANTUAR_SMASHING)t.stop=.65;
        else if(t.eating)t.stop=1.25;
        if(z->mIceTrapCounter>0)t.stop=std::max(2.35,t.stop);
        if(pendingIce<4.&&t.x-t.travel(pendingIce)>t.limit){
            if(t.canSlow)t.freezeAt=pendingIce;
            if(t.canSlow)t.damage+=20.;
        }
        foes.push_back(t);
    }
    std::sort(foes.begin(),foes.end(),[](const auto& a,const auto& b){return a.left<b.left;});
    std::array<bool,cells> claimed{};
    double worst=0.,pressure=0.,earliest=100.,mass=0.,giantNeed=0.;
    std::array<double,cells> available{};
    const double accuracy=std::clamp(w[80],.28,.95);
    for(auto& z:foes){
        Lane& l=lanes[z.r];
        for(int i=0;i<cells&&z.damage<z.hp;++i){
            const auto& a=board[i];int k=a.kind;
            double sx=i%9+.5,dx=z.x-sx;
            if(k==7||(k==2&&history.coffee[i]>0)){
                const double fuse=k==2?3.-history.coffee[i]*.01:1.-history.age[i]*.01;
                if(hit(z,i/9,sx,a.y,k,std::max(0.,fuse))>0.)z.damage+=1800.;
            }
            if(k==4&&z.r==i/9&&z.x-z.travel(std::max(0.,1.-history.age[i]*.01))>z.limit)
                z.damage+=1800.;
            if(i/9!=z.r||claimed[i])continue;
            if(k==6&&z.squashable&&!a.busy&&dx>=z.squashMin&&dx<=z.squashMax+.75){
                z.damage+=1800.;claimed[i]=true;
            }
        }
        if(z.damage>=z.hp)continue;
        // Count only throws available before first contact. A hypothetical
        // long-term kill must not suppress a save for a plant about to fall.
        for(int c=0;c<9&&z.hp>z.damage+z.projected;++c){
            int j=9*z.r+c;
            if(board[j].kind!=9||z.x<=c+.55)continue;
            const double end=std::min(24.,z.timeTo(z.x-std::max(c,l.last)-.75))-1.8;
            const double throws=std::min(std::max(0.,(end-available[j])/2.93),
                (z.hp-z.damage-z.projected)/(80.*accuracy));
            if(throws<=0.)continue;
            available[j]+=throws*2.93;
            z.projected+=throws*80.*accuracy;
            for(auto& other:foes)if(&other!=&z&&other.left>=z.left&&std::abs(other.r-z.r)<=1)
                other.projected+=clamp01((1.06-std::abs(z.x-other.x))/.70)*throws*26.*accuracy;
        }
        z.remaining=1.-.82*clamp01(z.projected/std::max(60.,z.hp-z.damage));
        if(z.giant&&z.hp-z.damage>1800.)giantNeed+=1.;
        z.home=z.timeTo(z.x-.15);
        z.front=l.last>=0?z.timeTo(z.x-l.last-1.):z.home;
        const double caution=std::clamp(w[81],.45,1.6);
        double u=1./(1.+std::pow(z.home/(9.*caution),2.));
        double m=1./(1.+std::pow(z.front/(8.*caution),2.));
        const double factor=1.+w[82]*z.speedRisk+w[83]*z.giant;
        z.risk=std::max(.01,(.06+w[84]*u+w[85]*m)*factor)*z.remaining;
        if(z.drive)z.risk+=.32*z.exposed;
        if(z.imp)z.risk+=.30+.12*w[47]*u;
        if(z.drive&&z.launch)z.risk+=.08*w[47]*z.exposed;
        z.weight=z.remaining*std::min(2.,(z.hp-z.damage)/600.);
        const double untilLost=z.timeTo(z.x-z.limit);
        const double timer=clamp01((17.-untilLost)/11.);
        const double position=clamp01((4.-z.x)/3.);
        // A flank with neither a valid thrower nor a free pot has to
        // buy both a site and a rescue. Price this before the final bite.
        const double need=z.remaining*std::max(timer,.82*position);
        l.urgent=std::max(l.urgent,need);
        l.contact=std::min(l.contact,untilLost);
        l.pressure+=z.risk;
        l.rush=std::max(l.rush,z.speedRisk);
        worst=std::max(worst,z.risk);pressure+=z.risk;mass+=1.;
        earliest=std::min(earliest,std::min(z.home,z.front+3.));
    }
    const double flowers=n[0],net=clamp01(flowers/12.),cash=clamp01(sun/350.);
    const double income=2.65+(flowers+.42*fresh)*std::clamp(w[86],.55,1.3);
    const double rush=clamp01(pressure/3.),waitCost=std::max(.11,w[87]+w[88]*clamp01(worst)-.15*net);
    const double safety=clamp01(earliest/18.);
    const double reserve=w[90]*net+w[91]*clamp01(mass/4.);
    // The public progress bar places a large-wave marker every ten waves.
    // Its proximity is one soft signal, never an instruction to wait.
    const double flag=clamp01((b.mCurrentWave%10-6.)/3.);
    const double fuseReady=std::max(cd[3],std::min({staged,cd[2]+.5,cd[8]+3.5}));
    double crisis=0.;
    for(const auto& line:lanes)crisis=std::max(crisis,line.urgent);
    const double gapCD=clamp01(std::min(fuseReady+2.,cd[7])/16.);
    const double horizon=clamp01((b.mNumWaves-b.mCurrentWave)/3.);
    const double cashFlow=clamp01((sun+income*6.-reserve-95.)/180.);
    // A blossom or mushroom on the last available tile can displace a save.
    // Estimate the fastest reachable squash separately for each visible giant.
    for(auto& z:foes)if(z.giant&&z.remaining>0.){
        for(int c=0;c<9;++c){
            const auto& a=board[9*z.r+c];
            if(a.kind>=0||b.CanPlantAt(c,z.r,kSeeds[a.pot?0:1])!=PlantingReason::PLANTING_OK)continue;
            const double eta=std::max({cd[6],a.pot?0.:cd[1]+.5,
                (cost[6]+(a.pot?0.:cost[1])-sun)/income});
            const double dx=z.x-c-.5;
            if(dx-z.travel(eta)<z.squashMin)continue;
            z.catchAt=std::min(z.catchAt,std::max(eta,z.timeTo(dx-z.squashMax))+1.8);
        }
    }
    const double patrol=clamp01(.4*net+.35*flag+.4*history.speed+.5*clamp01(giantNeed));
    double hold=0.;
    for(int i=0;i<cells;++i){
        const int r=i/9,c=i%9;
        if(b.mPlantRow[r]==PlantRowType::PLANTROW_DIRT||b.IsIceAt(c,r))continue;
        const Slot& slot=board[i];
        const Lane& lane=lanes[r];
        const bool morph=slot.kind==8;
        const bool bean=morph||(slot.kind==2&&slot.asleep&&
            !slot.bean&&!history.coffee[i]&&b.CanPlantAt(c,r,kSeeds[3])==PlantingReason::PLANTING_OK);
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

        double vacant=0.;
        around(i,[&](int j){vacant+=board[j].kind<0;});
        // A blocking pot can delay a smasher or a runner for one more
        // cooldown. Do not pay this bonus for a jump or a driving vehicle.
        double block=0.;
        for(const auto& z:foes)if(z.r==r&&z.remaining>0.&&z.x>=sx+.05&&
            !z.pogo&&!z.pole&&!z.drive&&!z.air){
            double contact=z.timeTo(z.x-sx-.55);
            block=std::max(block,z.risk*clamp01(1.-contact/4.));
        }
        const double lastSite=clamp01(2.-lane.empty);
        const double cheap=clamp01((sun+income*6.-125.)/165.);
        const double crowded=clamp01((lane.pressure-.25)/2.);
        const double availableSoon=clamp01((lane.contact-cd[4]-.5)/5.);
        const double vacantValue=lane.urgent+.32*crowded*net;
        if(setup&&ready[1]&&Legal(b,1+54+i)){
            s[1+54+i]=w[1]+1.9*cash+1.32*net-3.3*lane.empty-
                1.4*std::abs(c-lane.last-1.)-2.5*danger+
                (1.8+3.5*gapCD)*std::min(2.,block);
            const double spare=std::max(.0,1.-lane.empty);
            const double energy=clamp01((sun+income*4.-75.)/120.);
            const double reach=1.-.6*std::abs(sx-2.5)/7.;
            const double protect=energy*reach*(1.-.7*danger);
            s[1+54+i]+=spare*protect*(w[72]*(.28*net+.72*vacantValue)+
                w[73]*availableSoon*lane.urgent);
            s[1+54+i]-=w[74]*crisis*clamp01(crisis-lane.urgent)*clamp01(lane.empty);
        }
        for(int k=0;k<10;++k){
            if(k==1||k==3||k==5||(bean&&slot.kind!=k))continue;
            const bool doom=k==2||k==8,mushroom=doom;
            if(lift&&((k!=4&&(k<6||k>7))||sun<cost[k]||cd[k]>.5))continue;
            if(!bean&&!setup&&!lift&&b.CanPlantAt(c,r,kSeeds[k==8?2:k])!=PlantingReason::PLANTING_OK)continue;
            // Price the whole plan including coffee. A pre-planted sleeping
            // mushroom is a sunk cost. The bean itself has a three second fuse.
            const double price=(setup?cost[1]:0.)+(bean?0.:cost[k])+(mushroom?cost[3]:0.);
            const double prep=setup?std::max(cd[1],(cost[1]-sun)/income):0.;
            const double begin=bean?0.:std::max({cd[k],(price-(mushroom?cost[3]:0.)-sun)/income,
                prep+((lift||setup)?.5:0.)});
            const double toBean=morph?std::max(.5,3.5-history.age[i]*.01):bean?0.:k==8?3.5:.5;
            const double wait=mushroom?std::max({cd[3],(price-sun)/income,begin+toBean}):begin;
            if(wait>38.)continue;
            double val=doom?w[2]:w[k],best=0.,urgent=0.;
            if(k==0){
                const double rear=c>0?clamp01((4.-c)/3.):.1;
                val-=w[48]*rear*(lane.melons==0)*.5;
                val+=w[10]*flowers+-.16*lane.flowers+w[12]*depth+w[13]*progress+
                    -.95*cash+w[15]*danger+w[16]*worst+w[17]*rush+
                    w[18]*std::max(0.,flowers-12.)+-.22*(clamp01(1.-lane.empty)+
                    clamp01((3.-vacant)/2.)*(1.+history.airRaid)*(slot.covered?0.:1.));
            }else if(k==9){
                double direct=0.,splash=0.,spent=wait+1.8;
                for(const auto& z:foes){
                    if(z.r!=r||z.remaining<=0.||z.x<sx+.32)continue;
                    const double window=std::min(30.,z.timeTo(z.x-sx-.15))-spent;
                    const double need=z.hp-z.damage-z.projected;
                    if(window<=0.||need<=0.)continue;
                    const double damage=std::min(need,80.*accuracy*window/2.93);
                    spent+=2.93*damage/(80.*accuracy);
                    const double share=damage/std::max(80.,need);
                    best=std::max(best,z.risk*share);
                    direct+=damage/300.;
                    for(const auto& y:foes)if(&z!=&y&&std::abs(y.r-r)<=1&&y.remaining>0.)
                        splash+=clamp01((1.15-std::abs(z.x-y.x))/.85)*share;
                }
                const double cashAfter=sun+income*wait-price;
                const double liquidity=clamp01((cashAfter-reserve)/330.)-
                    clamp01((reserve+45.-cashAfter)/210.);
                const double exposure=lane.cats*(slot.covered?0.:.95);
                // A protected firing position retains the value of both
                // the ordinary melon and its possible upgrade.

                const double growth=net*(.8+.55*patrol+.35*lane.rush);
                const double backRow=clamp01((4.-c)/2.);
                val+=w[48]*backRow*(lane.melons==0)*.58-w[49]*clamp01((410.-sun)/240.);
                val+=w[64]*std::min(2.,direct)+w[65]*best+w[66]*std::min(2.,splash)+
                    w[67]*lane.melons+w[68]*liquidity+w[69]*growth+w[70]*depth+
                    w[71]*(danger+exposure)+.75*clamp01(lane.pressure);
            }else if(k==4){
                double crowd=0.,finish=0.,charging=0.,rushLine=0.,moving=0.,bulk=0.;
                const double delay=wait+1.;
                for(const auto& z:foes){
                    if(z.r!=r||z.remaining<=0.||z.x-z.travel(delay)<=z.limit)continue;
                    const double left=z.hp-z.damage;
                    const double share=std::min(1.,1800./std::max(1.,left));
                    const double gain=share*z.remaining;
                    best=std::max(best,z.risk*share);
                    crowd+=gain;
                    bulk+=gain*z.weight;
                    finish+=z.giant&&left<=1800.?gain:0.;
                    rushLine+=gain*z.speedRisk;
                    if(z.giant&&left>1800.&&z.carry)charging+=gain;
                    moving=std::max(moving,gain*clamp01((3.7-z.x)/3.5));
                }
                if(crowd<=0.)continue;
                val+=(1.2159740944636357)*std::min(crowd,6.)+(6.846237030867504)*best+(0.7769310618966994)*moving+
                    (0.8038447919640235)*std::min(4.,bulk)+(2.831689839258535)*std::min(2.,finish)+(1.1789245423452719)*std::min(rushLine,2.);
                val-=(0.385767430272006)*charging+1.5*danger+.42*w[19]*clamp01(1.-best);
            }else if(k==6){
                double contact=0.,gain=0.,bulk=0.,extra=0.,main=0.,x0=0.;
                bool locked=false;
                for(const auto& z:foes){
                    if(z.r!=r||z.remaining<=0.)continue;
                    const double dx=z.x-sx-z.travel(wait);
                    if(!z.squashable||dx<z.squashMin||z.x-z.travel(wait+1.8)<=z.limit)continue;
                    const double eta=std::max(0.,z.timeTo(z.x-sx-z.squashMax)-wait);
                    double effect=1./(1.+eta*.3);
                    const double closeness=clamp01(1.-std::abs(dx-.62)*.52);
                    if(!locked){x0=dx;locked=true;}
                    else if(std::abs(dx-x0)>.65)continue;
                    effect*=z.remaining*std::min(1.,1800./std::max(1.,z.hp-z.damage));
                    if(z.giant&&z.hp-z.damage<=1800.)effect*=1.45;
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
                // Spending coffee locks both Doom-shrooms out for eight
                // seconds. A committed squash may still finish a giant.
                const double sparePacket=bean?std::min(cd[2]+.5,cd[8]+3.5):
                    cd[k==8?2:8]+(k==8?.5:3.5);
                const double spare=asleep>(bean?1:0)?std::min(staged,sparePacket):sparePacket;
                const double backup=doom?std::min(cd[7],std::max(wait+8.,spare)+2.):fuseReady+2.;
                double missed=0.,liability=0.,lateHit=0.,copyRisk=0.;
                for(const auto& z:foes){
                    if(z.remaining<=0.)continue;
                    if(z.r==r&&z.x>sx-.25&&!z.air&&!z.pole&&!z.pogo){
                        const double touch=z.timeTo(z.x-sx-.50);
                        const double loss=clamp01((fuse-touch-(z.giant||z.drive?.6:2.4))/2.);
                        copyRisk+=loss*z.remaining;
                    }
                    double effect=hit(z,r,sx,slot.y,doom?2:k,fuse);
                    const double exposed=clamp01((std::min(12.,backup+2.)-z.home+1.)/6.);
                    missed=std::max(missed,(1.-effect)*z.risk*exposed);
                    if(effect<=0.)continue;
                    lateHit+=effect*clamp01((fuse-z.front-1.)/5.)*z.remaining;
                    if(z.giant){
                        const double remaining=z.hp-z.damage;
                        // A healthy giant needs two hits. The first one
                        // can launch an imp if it crosses half HP while
                        // carrying the imp and still right of pixel 400.
                        const bool throws=z.carry&&z.x-z.travel(fuse)>CellX(460.);

                        const double assist=std::min(backup+1.,z.catchAt);
                        const double funds=clamp01((sun+income*fuse-price)/
                            (z.catchAt<=backup+1.?75.:150.));
                        const double paired=clamp01((fuse+2.5-assist)/2.)*funds;
                        if(throws&&remaining>1800.){
                            // Roof throw: an imp starts 133 px left of the
                            // visible giant. Use the midpoint of the random
                            // range, not the game's draw. Height 88, g=.05.
                            const double px=LAWN_XMIN+80.*(z.x-z.travel(fuse))-60.;
                            const double dist=px-540.-(px>680.?50.:0.);
                            const double vz=.025*dist/3.;
                            const double air=(vz+std::sqrt(vz*vz+8.8))/.05;
                            const double land=CellX(px-133.-3.*air+60.);
                            double defended=0.;
                            for(int col=0;col<9&&col+.6<land;++col)
                                if(board[z.r*9+col].kind==9)defended+=clamp01((land-col-.5)/2.);
                            liability+=effect*(1.-paired)*(1.-clamp01(defended))*
                                (.45+.55*clamp01((3.-land)/2.));
                        }
                        const double finish=remaining<=1800.?1.55+.55*z.throwing:
                            .42+.88*paired-(throws?.45:0.)*(1.-paired);
                        giant+=effect*finish;
                    }
                    effect*=std::min(1.,1800./std::max(1.,z.hp-z.damage));
                    best=std::max(best,effect*z.risk);
                    covered[z.r]=std::max(covered[z.r],effect);
                    hits+=effect*z.remaining;urgent+=effect*z.risk;bulk+=effect*z.weight;
                    fast+=effect*z.speedRisk;
                }

                // The copy can be bought for a *future* use without
                // reserving the bean now. Prefer a safe site with wide
                // coverage, and price it against the next melon and save.
                if(k==8&&!bean&&begin<=.5&&ready[8]){
                    const double width=1./(1.+.46*std::abs(r-2.)+.24*std::abs(c-4.5));
                    const double shortage=clamp01((reserve+price-sun)/160.);
                    const double strategic=net*cashFlow*horizon*width;
                    const double stored=w[40]*strategic*(.76+.24*gapCD)-
                        w[41]*(asleep+.52)-w[42]*(std::min(1.5,copyRisk)+clamp01(slot.bungee))-
                        w[95]*shortage-w[97]*worst-waitCost*begin-1.8*danger;
                    const int card=setup?1:8,act=1+card*54+i;
                    if(ready[card]&&Legal(b,act))s[act]=std::max(s[act],stored);
                }
                if(hits<=0.)continue;
                val-=w[43]*std::min(2.,liability)+w[44]*std::min(2.,missed);
                if(doom){
                    // Leave an ignition square and an unspent card for a
                    // second threat, unless the current burst justifies it.
                    const double fragile=clamp01(1.-best/1.6);
                    if(!bean)val-=w[41]*std::min(2,asleep)*(.4+.6*fragile);
                    if(k==8&&!bean)val+=w[8]*clamp01((earliest+cd[3]-2.)/7.);
                    val-=w[42]*std::min(1.6,copyRisk)*clamp01((wait-.5)/3.);
                    val-=w[45]*horizon*fragile*(clamp01((3.-vacant)/3.)+.4*(1.-depth));
                    val-=.45*w[44]*std::min(2.,lateHit)*clamp01((wait-.5)/4.);
                }
                for(double coveredHere:covered)rows+=coveredHere;
                int j=doom?20:30;
                // Clearing healthy, distant targets can advance the next
                // wave while leaving the mass-damage cards on cooldown.
                double premature=safety*clamp01(1.-best);
                const double scarcity=clamp01((backup-wait)/22.)*patrol*
                    (1.-clamp01(best/1.5))*(1.-clamp01(hits/7.));
                val-=(5.323991674942199)*scarcity;
                // When a second shot is unavailable, wait for multiple
                // giants to share the same area if they are still distant.
                const double spareTime=clamp01((earliest-fuse-1.)/6.);
                val-=w[19]*spareTime*clamp01(1.-best*.6);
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
            if(slot.bungee>0.){
                const double fuse=mushroom?3.:k==7?1.:k==6?1.8:30.;
                val-=w[47]*2.*clamp01(1.+fuse+wait-slot.bungee);
            }
            const double rescue=clamp01((8.-earliest)/7.);
            const double shortage=clamp01((price+75.-sun)/75.);
            if(k==0||k==9)val-=w[94]*rescue*shortage;
            if(k==6){
                val+=w[98]*clamp01(best)*rescue;
                if(setup)val+=w[98]*std::min(1.,block)*clamp01(cd[6]/3.);
            }
            if(mushroom&&!bean)val-=w[94]*rescue*clamp01((price-sun)/85.);
            if(k==9){
                // Give the first thrower in a vacant row credit for future
                // shots. Outer lanes have only one possible splash neighbor.
                const double vacancy=lane.melons==0?1.:.0;
                const double edge=(r==0||r==4)?1.:0.;
                const double readyCash=clamp01((sun+income*3.-230.)/180.);
                val+=vacancy*net*readyCash*(w[11]+w[92]*edge)*(.36+.64*safety)-
                     w[93]*std::max(0.,danger-.22);
            }
            if(lift){
                if(best<.72)continue;
                val-=std::max(8.,w[96]);
            }
            if(k!=0)val-=w[97]*std::max(0.,worst-best);
            val-=waitCost*wait;
            if(k==0||k==9){
                val-=w[73]*lastSite*vacantValue*(1.-cheap*.45);
                val-=w[75]*crisis*clamp01((price+125.-sun)/130.);
            }
            const double imminence=clamp01((7.-lane.contact)/5.);
            if(k==4){
                val+=w[76]*lane.urgent+w[77]*imminence;
                val-=w[78]*(1.-lane.urgent)*crisis;
            }
            if(k==6){
                val+=w[77]*lane.urgent*clamp01(best);
                val+=w[78]*imminence*clamp01(best);
            }
            if(k==7||doom)val+=w[78]*clamp01(best)*crisis;
            val-=w[79]*crisis*clamp01((wait-.5)/4.);
            if(lift)val-=w[79]*(1.-lane.urgent);
            if(setup&&!doom&&k!=7)val-=w[74]*clamp01(crisis-lane.urgent);
            const double risk=clamp01((8.-earliest)/6.);
            val-=w[98]*risk*clamp01((wait-.5)/4.);
            if(k==6||k==7||doom)
                val+=w[98]*risk*clamp01((best-.8)/1.5)*clamp01(1.-wait/3.);
            const int first=bean?3:setup?1:k;
            const int action=lift?kFirstShovel+i:1+first*54+i;

            const double lostTime=clamp01((wait-earliest)/4.)*clamp01(worst);
            if(morph){
                // This is an estimate of waiting, never an early wake-up.
                hold=std::max(hold,val-w[44]*lostTime-w[79]*crisis*clamp01(wait/3.));
                continue;
            }
            if(lift||(ready[first]&&Legal(b,action))){
                const double late=std::max(0.,wait-(mushroom?4.:2.));
                // Until a multi-card plan is affordable a liquid reserve is
                // preferable to several idle pots or unprotected mushrooms.
                if((setup||(!bean&&mushroom))&&late>0.)
                    hold=std::max(hold,val+.07*late-w[98]*std::min(1.,block));
                s[action]=std::max(s[action],val);
            }else if(!ready[first]&&(cd[first]>0.||cost[first]>sun))
                hold=std::max(hold,val-w[44]*lostTime-w[79]*crisis*clamp01(wait/3.));
        }
    }
    s[0]=hold+w[99];
    return s;
}
} // namespace roofcover20

} // namespace damage

struct Memory {
    int wave=-1,seen=0;double farms=0.;
    double peak=0.;
};
Memory memory;
void reset(){memory=Memory{};damage::roofcover20::reset();}

struct Row {
    int normal=0,winter=0,front=-1;
    double pressure=0.,fast=0.,coverage=0.;
};
struct Walker {
    int row;
    double x,halfWidth,speed,hp,pause,priority;
    double at(double seconds)const{return x-speed*std::max(0.,seconds-pause);}
};

TVScores scores(Board& b,const TVWeights& w){
    const double sun=b.mSunMoney+b.CountSunBeingCollected();
    std::array<Row,6> lanes{};
    std::array<bool,54> base{};
    std::array<double,54> durability{};
    std::array<double,10> cd{};
    int flowers=0,winter=0,ordinary=0;
    for(int k=0;k<10;++k)cd[k]=std::ceil(CoolingTicks(b.mSeedBank->mSeedPackets[k])/double(kStep))*.5;
    for(auto p:b.mPlants){
        const int r=p->mRow,c=p->mPlantCol,i=r*9+c;
        if(p->NotOnGround()||r<0||r>=5||c<0||c>8)continue;
        auto& row=lanes[r];
        if(p->mSeedType==SEED_SUNFLOWER)++flowers;
        else if(p->mSeedType==SEED_MELONPULT){
            base[i]=true;durability[i]=clamp01(p->mPlantHealth/300.);
            ++row.normal;++ordinary;
        }else if(p->mSeedType==SEED_WINTERMELON){
            ++row.winter;++winter;
        }else continue;
        row.front=std::max(row.front,c);
    }
    const double net=clamp01(flowers/12.),income=2.65+flowers*std::clamp(w[86],.55,1.3);
    double visible=0.,danger=0.,rush=0.;
    std::vector<Walker> walkers;
    walkers.reserve(b.mZombies.mSize);
    for(auto z:b.mZombies){
        const int r=z->mRow;
        if(r<0||r>=5||!CanBreach(*z)||z->mZombieType==ZOMBIE_BUNGEE)continue;
        const auto rect=z->GetZombieRect();
        if(rect.mX>WIDE_BOARD_WIDTH||!z->EffectedByDamage(127U))continue;
        const bool pogo=z->mZombieType==ZOMBIE_POGO&&z->mHasObject;
        auto anim=b.mApp->ReanimationTryToGet(z->mBodyReanimID);
        double v=std::abs(WalkMotion(*z,anim,!z->ZombieNotWalking()).mean)*100./80.;
        if(v<.035)v=.49*ZombieSpeed(*z);
        if(pogo)v=(z->IsMovingAtChilledSpeed()?.43:1.)*(.42+.28*clamp01(ZombieSpeed(*z)));
        v=std::clamp(v,.065,.9);
        const double stop=z->mIceTrapCounter>0?2.3:z->mIsEating?1.3:0.;
        const double position=CellX(rect.mX+rect.mWidth*.5);
        const double hp=std::max(1,z->mBodyHealth)+std::max(0,z->mHelmHealth)+
            .5*std::max(0,z->mShieldHealth);
        auto& row=lanes[r];
        const double front=std::max(0.,(position-row.front-1.)/v)+stop;
        const double home=std::max(0.,(position-.35)/v)+stop;
        const double fast=std::max(double(pogo),clamp01((v-.17)/.3));
        const double pressure=clamp01(std::max(1.-home/14.,.74-front/14.)*(1.+.24*fast));
        visible+=hp;
        danger=std::max(danger,pressure);
        rush=std::max(rush,fast);
        row.fast=std::max(row.fast,fast);
        row.pressure+=pressure;
        if(!z->EffectedByDamage(13U))continue;
        const double chill=z->CanBeChilled()?(z->IsMovingAtChilledSpeed()?.18:1.):0.;
        const double value=chill*(.32+.35*fast+.25*pressure+.32*clamp01(hp/650.));
        walkers.push_back({r,position,rect.mWidth/160.,v,hp,stop,value});
    }
    // The health threshold for advancing the wave is random. Use a visible
    // peak and the age of the last observed wave change as proxies, without
    // accessing the spawn timer, hidden wave members or the sampled threshold.
    if(memory.wave!=b.mCurrentWave||memory.seen>b.mMainCounter){
        memory.wave=b.mCurrentWave;memory.seen=b.mMainCounter;memory.peak=0.;
    }
    memory.peak=std::max(memory.peak,visible);
    const double age=(b.mMainCounter-memory.seen)*.01;
    const double health=visible/std::max(1.,memory.peak);
    const double pacing=clamp01((health-.46)/.45)*clamp01(1.-age/28.)*
        (1.-danger)*clamp01(visible/510.)*(b.mCurrentWave<b.mNumWaves);
    const double ignite=std::max(cd[3],std::min(cd[2]+.5,cd[8]+3.5));
    const double busy=clamp01(std::min(ignite+2.,cd[7])/14.);
    const double savings=w[90]*net+w[91]*clamp01(walkers.size()/4.);
    auto& packet=b.mSeedBank->mSeedPackets[5];
    const double price=b.GetCurrentPlantCost(packet.mPacketType,packet.mImitaterType);
    const double until=std::max(cd[5],(price-sun)/income);
    for(int r=0;r<5;++r){
        auto& row=lanes[r];
        double access=0.;
        for(int j=std::max(0,r-1);j<=std::min(4,r+1);++j){
            const auto& adj=lanes[j];
            const double transfer=r==j?1.:.49;
            access+=transfer*(1.+.38*adj.fast+.32*clamp01(adj.pressure))/(1.+1.7*adj.winter);
        }
        row.coverage=access/(1.+row.winter);
    }

    memory.farms=std::max(double(flowers),.993*memory.farms);
    const double decline=clamp01((memory.farms-flowers)/5.);
    const double finish=clamp01((b.mCurrentWave+5.-b.mNumWaves)/5.);
    const double shortfall=clamp01((360.-sun-income*5.)/240.);
    const double conserve=clamp01(.68*decline+.77*finish+.6*shortfall);
    TVWeights p=w;
    const double growing=clamp01((24.-flowers)/8.)*(1.-finish);
    const double lag=clamp01((23.-age)/15.);
    const double lull=clamp01((health-.35)/.45)*lag*(1.-danger);
    const double expand=growing*(.35+.65*net);
    p[0]+=w[48]*(.42*expand+decline*(1.-finish));
    // Price the lost seconds of farming and packet recharge even if a
    // blast has many visible targets. Let crowd pressure offset the delay.
    p[2]-=w[19]*lull*(.6+.4*growing);
    p[6]-=.34*w[19]*lull;
    p[7]-=.78*w[19]*lull;
    p[40]-=w[19]*clamp01(1.-sun/420.)*growing;
    p[48]=w[48]*clamp01((flowers-12.)/9.);
    p[49]=w[49]*clamp01((19.-flowers)/7.);
    p[19]=w[19]*lull;
    p[0]-=w[48]*finish;
    p[9]-=w[49]*conserve;
    const double build=net*clamp01((sun+income*5.-190.)/170.)*(1.-finish);
    // The opportunity cost of a short burst falls when a breach is imminent.
    p[4]=w[4]-.35*w[19]*build*(1.-danger);
    p[7]-=w[49]*build*(1.-danger);

    p[5]=-1e7;
    p[26]=2.25;p[36]=2.65;
    for(int k:{2,7}){
        const double other=k==2?cd[7]:ignite;
        const double exposure=clamp01((other-cd[k])/24.)*(1.-danger);
        const int early=k==2?24:k==7?34:44;
        p[early]-=w[26]*pacing+w[36]*exposure;
        p[k]-=.35*w[36]*exposure*net+.27*w[26]*pacing;
    }
    const double foundation=net/(1.+ordinary+.55*winter);
    const double leverage=foundation*clamp01((sun+income*4.-230.)/180.);
    p[9]+=w[46]*leverage;

    // Greater splash control allows a second shot. Keep physical damage
    // and accuracy bounded instead of counting a slow as a kill.
    p[80]=std::clamp(w[80]+.09*clamp01(winter/2.),.28,.95);
    auto out=damage::roofcover20::scores(b,p);
    for(int i=0;i<54;++i){
        const int r=i/9,c=i%9;
        const int upgrade=1+5*54+i,melon=1+9*54+i,flower=1+i;
        out[upgrade]=-1e7;
        if(r>=5)continue;
        const auto& row=lanes[r];
        const double reach=1./(1.+.9*c);
        const double vacancy=row.coverage/(1.+row.normal+row.winter);
        // Occupying the longest safe firing position with a producer
        // carries a larger opportunity cost on unprotected neighboring lanes.
        if(out[flower]>-1e6)out[flower]-=w[56]*reach*vacancy*.45;
        if(out[melon]>-1e6)out[melon]+=w[56]*(.25+.75*reach)*vacancy*net;
        if(!base[i]||b.CanPlantAt(c,r,SEED_WINTERMELON)!=PlantingReason::PLANTING_OK)continue;

        // A melon must first have a target in its own lane. The projectile
        // then splashes a 60-pixel horizontal rectangle on adjacent rows.
        // Approximate the first two landing windows, each victim once.
        const Walker* lead=nullptr;
        const Walker* second=nullptr;
        const double flight=until+2.;
        double threat=0.;
        for(const auto& z:walkers)if(z.row==r){
            const double dx=z.x-c-.85;
            if(dx<-.45)continue;
            threat=std::max(threat,clamp01(1.-(dx/z.speed+z.pause)/6.));
            if(z.at(flight)<c+.7)continue;
            if(!lead||z.x<lead->x){second=lead;lead=&z;}
            else if(!second||z.x<second->x)second=&z;
        }
        double direct=0.,splash=0.;
        if(lead){
            const Walker* next=lead->hp<=80.&&second?second:lead;
            direct=lead->priority+(next==lead?0.:.4*next->priority);
            for(const auto& z:walkers){
                if(std::abs(z.row-r)>1||&z==lead||&z==next)continue;
                const double width=z.halfWidth+.375;
                const double a=clamp01((width+.22-std::abs(z.at(flight)-lead->at(flight)))/.46);
                const double b2=clamp01((width+.22-std::abs(z.at(flight+2.93)-next->at(flight+2.93)))/.46);
                splash+=z.priority*std::max(a,.42*b2)/(1.+.75*lanes[z.row].winter);
            }
        }
        const double cash=sun+until*income-price;
        const double buffer=clamp01((cash-savings)/185.)-
            clamp01((savings+30.-cash)/145.)*(1.+.75*danger);
        double score=w[5]-w[49]*conserve+w[50]*direct+w[51]*std::min(2.5,splash)+w[52]*row.coverage+
            w[53]*row.winter+w[54]*(threat+.35*(1.-durability[i]))+
            w[55]*(buffer+.47*net)+w[56]*reach-
            w[97]*danger*.75-std::max(.20,w[87]+w[88]*danger)*until;
        score+=w[14]*build*(row.winter==0)*(.38+.62*clamp01(1.-threat))-
               w[93]*threat-w[94]*danger*clamp01((125.-cash)/125.);
        if(Legal(b,upgrade))out[upgrade]=score;
        else if(cd[5]>0.||sun<price)out[0]=std::max(out[0],score+w[99]);
    }
    return out;
}
} // namespace roofsites20
