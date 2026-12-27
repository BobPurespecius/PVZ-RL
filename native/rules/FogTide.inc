// [9,16,15,27,14,8,17,23,2,24]. All projections use the visible board.
// Evaluate a complete purchase, execute its first legal action, then rescore.
namespace fogtide20 {
constexpr int cells=54;
enum Card { Sun,Pad,Doom,Blow,Ice,Puff,Squash,Tall,Cherry,Sea };
struct Memory {
    int tick=-1;
    double balloons=0.;
    std::array<int,cells> kind{},age{};
    std::array<double,6> traffic{};
};
Memory memory;
void reset(){memory=Memory{};}

struct Slot {
    bool fog=false,water=false,pad=false;
    int kind=-1;
    double hp=0.,y=0.,spent=0.;
};
struct Lane {
    int last=-1,outermost=-1,farm=0,puffs=0,clear=0;
    double mouths=0.,crowd=0.,pressure=0.;
    int wall=-1;
    double durability=0.,swimmers=0.;
    // Keep the first barrier inside the visible runway. Two or three
    // short-range shooters can then fire at its point of contact.
    double screen()const{return std::clamp(clear-1.5,2.5,3.5);}
};
struct Enemy : TVThreat {
    bool air=false,back=false,tunnel=false,chews=false,spore=false,smash=false;
    bool riding=false,jumping=false;
    double speedRisk=0.,stop=0.,home=0.,front=0.,mass=0.,bulk=0.;
    double jaw=0.,block=0.,barrier=-1.;
    double travel(double dt) const {
        return (back?-v:v)*std::max(0.,dt-stop);
    }
    double eta(double distance) const {
        return stop+std::max(0.,distance)/v;
    }
};
// Both radial burns use damage flags 127, which include
// balloons, tunnelling diggers and submerged snorkels. Doom's row range is
// only a first filter. Use the real 250 px circle even for a central pad.
double burn(const Enemy& z,int r,double sx,double y,int k,double dt){
    if(std::abs(z.r-r)>(k==Doom?3:1))return 0.;
    const double d=z.travel(dt);
    if(z.x-d<=z.limit||z.left-80.*d>WIDE_BOARD_WIDTH)return 0.;
    const double x=LAWN_XMIN+80.*(sx+d);
    const double dx=x-std::clamp(x,z.left,z.right),dy=y-std::clamp(y,z.top,z.bottom);
    const double radius=k==Doom?250.:115.;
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
    const bool protectedShot=z.barrier>sx&&z.barrier-sx<=2.55;
    const double last=z.eta(dx-.02)+(protectedShot?z.block:0.);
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
    int hidden=0,big=0,emptyPads=0;
    for(int i=0;i<cells;++i){
        const int c=i%9,r=i/9;
        auto& a=board[i];
        a.fog=Fogged(b,r,c);
        a.water=b.IsPoolSquare(c,r);
        a.y=b.GridToPixelY(c,r)+40.;
        if(a.fog)++hidden;else ++lanes[r].clear;
    }
    for(auto p:b.mPlants){
        const int r=p->mRow,c=p->mPlantCol;
        if(r<0||r>=6||c<0||c>=9)continue;
        auto& a=board[9*r+c];
        if(a.fog||p->mDead)continue;
        const int k=PlantKind(p->mSeedType);
        if(k<0||k>=10)continue;
        ++n[k];
        if(k==Pad){a.pad=true;continue;}
        a.kind=k;a.hp=p->mPlantHealth;
        auto& l=lanes[r];
        if(k==Sun){
            ++l.farm;l.last=std::max(l.last,c);
            if(p->mState==STATE_SUNSHROOM_BIG)++big;
        }
        if(k==Tall&&p->mPlantHealth>l.durability){l.wall=c;l.durability=p->mPlantHealth;}
        if(k==Puff||k==Sea){++l.puffs;l.outermost=std::max(l.outermost,c);}
    }
    double pendingIce=1e6;
    for(int i=0;i<cells;++i){
        const auto& a=board[i];
        if(a.kind!=memory.kind[i])memory.age[i]=0;
        memory.kind[i]=a.kind;
        memory.age[i]+=std::min(kStep,dt);
        if(a.kind==Ice)pendingIce=std::max(0.,1.-memory.age[i]*.01);
        if(a.pad&&a.kind<0)++emptyPads;
    }
    std::vector<Enemy> foes;
    double air=0.;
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
        t.back=z->IsWalkingBackwards();
        t.tunnel=phase==PHASE_DIGGER_TUNNELING;
        t.drive=type==ZOMBIE_ZAMBONI||type==ZOMBIE_CATAPULT;
        t.spore=z->EffectedByDamage(9U);t.smash=z->EffectedByDamage(13U);
        const bool pole=phase==PHASE_POLEVAULTER_PRE_VAULT||phase==PHASE_POLEVAULTER_IN_VAULT;
        t.riding=phase==PHASE_DOLPHIN_RIDING;
        t.jumping=phase==PHASE_DOLPHIN_IN_JUMP;
        const bool ride=t.riding||t.jumping;
        // FindSquashTarget excludes both dolphin phases, even though
        // these enemies satisfy the damage mask of a landing squash.
        if(ride||phase==PHASE_DOLPHIN_INTO_POOL||phase==PHASE_SNORKEL_INTO_POOL||
           phase==PHASE_POLEVAULTER_IN_VAULT)t.smash=false;
        const auto attack=z->GetZombieAttackRect();
        t.jaw=CellX(attack.mX+attack.mWidth);
        if(!t.air&&board[r*9].water)++lanes[r].swimmers;
        const bool pogo=type==ZOMBIE_POGO&&z->mHasObject;
        t.chews=!t.air&&!t.drive&&!t.tunnel&&!pole&&!ride&&!pogo;
        const bool direct=t.air||t.drive||t.tunnel||ride||pogo||phase==PHASE_SNORKEL_WALKING_IN_POOL;
        double v=direct?ZombieSpeed(*z):std::abs(WalkMotion(*z,
            b.mApp->ReanimationTryToGet(z->mBodyReanimID),!z->ZombieNotWalking()).mean)*100./80.;
        if(v<.035)v=.48*ZombieSpeed(*z);
        if(direct&&z->IsMovingAtChilledSpeed()&&!t.jumping)v*=.5;
        t.v=std::clamp(v,.045,1.2);
        t.speedRisk=std::max(clamp01((t.v-.17)/.32),double(pole||ride||pogo||type==ZOMBIE_JACK_IN_THE_BOX));
        t.hp=std::max(1,z->mBodyHealth-(z->CanLoseBodyParts()?z->mBodyMaxHealth/3-1:0))+
             std::max(0,z->mHelmHealth)+std::max(0,z->mShieldHealth);
        t.canSlow=z->CanBeFrozen()&&!z->IsMovingAtChilledSpeed();
        if(t.eating)t.stop=1.2;
        if(z->mIceTrapCounter>0)t.stop=board[r*9].water?1.5:2.3;
        if(pendingIce<2.&&t.canSlow&&t.x-t.travel(pendingIce)>t.limit){
            t.stop+=board[r*9].water?3.:5.;t.damage+=20.;
        }
        const double back=type==ZOMBIE_FOOTBALL||type==ZOMBIE_POLEVAULTER||
                          phase==PHASE_DOLPHIN_WALKING_IN_POOL?60.:0.;
        t.squashMin=x-CellX(t.right+20.+back);
        t.squashMax=x-CellX(t.left-25.-(t.eating?110.:70.));
        if(phase==PHASE_POLEVAULTER_PRE_VAULT)t.squashMax=x-CellX(t.left+20.);
        ++lanes[r].crowd;
        if(t.chews)++lanes[r].mouths;
        if(t.air)++air;
        foes.push_back(t);
    }
    memory.balloons=air>0.?1.:memory.balloons*std::exp(-dt*.00012);
    for(int r=0;r<6;++r)memory.traffic[r]=std::max(memory.traffic[r]*std::exp(-dt*.00065),
                                                   clamp01(lanes[r].crowd/3.));
    if(std::none_of(ready.begin(),ready.end(),[](bool a){return a;}))return s;
    std::sort(foes.begin(),foes.end(),[](const auto& a,const auto& b){return a.left<b.left;});
    double worst=0.,pressure=0.,earliest=100.,mass=0.;
    std::array<bool,cells> claimed{};
    for(auto& z:foes){
        auto& l=lanes[z.r];
        // A nut only protects against enemies still in front of it.
        // GetPlantRect starts ten px inside the tile. The engine needs
        // at least 20 px of overlap with the bite or vault rectangle.
        if(l.wall>=0&&!z.air&&!z.drive&&!z.tunnel&&!z.back&&
           z.jaw>=l.wall+.375&&(z.chews||z.riding||z.jumping)){
            const double mouths=std::max({1.,l.swimmers,l.mouths});
            const double seconds=l.durability/(100.*mouths);
            z.block=std::clamp(w[49],.25,1.15)*std::min(24.,seconds);
            if(z.jumping)z.block*=.30;
            z.barrier=l.wall+.5;
        }
        double stall=0.;
        for(int i=0;i<cells&&z.damage<z.hp;++i){
            auto& a=board[i];
            const int k=a.kind;
            if(k<0)continue;
            const double sx=i%9+.5,dx=z.x-sx;
            if(k==Doom||k==Cherry){
                if(burn(z,i/9,sx,a.y,k,std::max(0.,1.-memory.age[i]*.01))>0.)z.damage=z.hp;
            }
            if(k==Blow&&z.air&&memory.age[i]<=50)z.damage=z.hp;
            if(i/9!=z.r)continue;
            if(k==Squash&&z.smash&&!claimed[i]&&dx>=z.squashMin){
                z.damage+=1800.;claimed[i]=true;
            }
            if((k==Puff||k==Sea)&&z.chews&&dx>=-.1)
                stall+=.01*a.hp/std::max(1.,l.mouths*.65);
        }
        if(z.damage>=z.hp)continue;
        if(z.spore)for(int i=z.r*9;i<z.r*9+9;++i){
            auto& a=board[i];
            if(a.kind==Puff||a.kind==Sea)
                z.damage+=std::clamp(w[80],.25,1.)*spores(z,i%9+.5,0.,z.hp-z.damage,a.spent);
        }
        z.remaining=clamp01((z.hp-z.damage)/std::max(80.,z.hp));
        z.mass=.08+.92*z.remaining;
        z.bulk=std::min(2.,std::max(0.,z.hp-z.damage)/600.);
        // Diggers turn toward the income plants before leaving to the right.
        // A balloon going overhead threatens the house but not production.
        // Do not mistake the low velocity at the apex of a jump for
        // a stationary enemy. A rider can land behind an ordinary plant.
        const double landing=z.jumping&&z.block<1.?1.18:0.;
        if(z.jumping)z.v=std::max(z.v,.22);
        z.home=z.back?65.:z.eta(z.x-.15-landing)+std::min(5.,stall)+z.block;
        z.front=l.last<0||z.air?z.home:z.back?z.eta(-z.x):
            z.eta(z.x-l.last-1.-landing)+std::min(4.,stall)+(l.wall>l.last?z.block:0.);
        const double caution=std::clamp(w[81],.45,1.6);
        const double u=1./(1.+std::pow(z.home/(9.*caution),2.));
        const double m=1./(1.+std::pow(z.front/(8.*caution),2.));
        const double factor=1.+w[82]*z.speedRisk+w[83]*(z.tunnel||z.back);
        const double screened=1./(1.+z.block/16.);
        z.risk=std::max(.01,(.06+w[84]*u+w[85]*m)*factor*z.mass*screened);
        l.pressure=std::max(l.pressure,z.risk);
        worst=std::max(worst,z.risk);pressure+=z.risk;mass+=z.mass;
        if(z.remaining>.2)earliest=std::min(earliest,std::min(z.home,z.front+3.));
    }
    const double farms=n[Sun],income=std::max(.05,(.62*(farms-big)+1.03*big)*std::clamp(w[86],.55,1.4));
    const double net=clamp01(income/9.),cash=clamp01(sun/350.),rush=clamp01(pressure/3.);
    const double visibilityLoss=double(hidden)/cells,safety=clamp01(earliest/18.);
    const double reserve=std::max(0.,w[90]*net+w[91]*clamp01(mass/4.)+w[92]*memory.balloons);
    const double waitCost=std::max(.09,w[87]+w[88]*clamp01(worst)-.1*net);
    double hold=0.;
    int planned=-1;
    for(int i=0;i<cells;++i){
        const int r=i/9,c=i%9;
        const auto& a=board[i];
        const auto& l=lanes[r];
        if(!a.fog&&b.IsIceAt(c,r))continue;
        const bool lift=a.kind>=0;
        if(lift&&((a.kind!=Puff&&a.kind!=Sea)||!Legal(b,kFirstShovel+i)))continue;
        const double sx=c+.5,depth=c/8.;
        double danger=0.,crush=0.;
        for(const auto& z:foes){
            if(z.r!=r||z.mass<=0.||z.air||z.tunnel)continue;
            const double dx=(z.x-sx)*(z.back?-1.:1.);
            if(dx<-.35)continue;
            const double eta=z.eta(dx-.48)+(z.barrier>sx?z.block:0.);
            danger=std::max(danger,z.mass/(1.+eta/6.));
            if(z.drive)crush+=clamp01((2.2-eta)/1.7);
        }
        const bool padSite=a.water&&!a.pad&&!lift;
        const int padAction=1+54*Pad+i;
        if(padSite&&ready[Pad]&&Legal(b,padAction)){
            // A spare pad is optional. The combined attack below can bid on
            // the very same action whether or not speculative setup pays.
            const double space=clamp01(1.-std::abs(sx-std::max(1.,l.clear-1.5))/4.);
            s[padAction]=w[1]+w[93]*cash+w[94]*emptyPads+w[19]*space-
                3.*danger-std::max(0.,reserve+cost[Pad]-sun)*.025;
        }
        for(int k=0;k<10;++k){
            if(k==Pad)continue;
            const bool free=k==Puff||k==Sea;
            const bool blast=k==Doom||k==Cherry;
            const bool setup=padSite&&k!=Sea;
            if(k==Sea&&!padSite)continue;
            if(free&&(!ready[k]||lift||setup))continue;
            if(setup&&(k==Ice||k==Blow||k==Sun))continue;
            if(lift&&(!blast||!ready[k]||(a.water&&!a.pad)))continue;
            // A sea-shroom occupies bare water. It cannot turn directly
            // into a shooting platform or a nut, even after lifting it.
            const int first=setup?Pad:k;
            const int action=lift?kFirstShovel+i:1+54*first+i;
            // Only public legal actions are queried in fog. Never test
            // hypothetical future plantings or occupied cells there.
            const bool can=lift||(ready[first]&&Legal(b,action));
            if(!can&&(a.fog||ready[first]||
                b.CanPlantAt(c,r,kSeeds[first])!=PlantingReason::PLANTING_OK))continue;
            const double price=cost[k]+(setup?cost[Pad]:0.);
            const double prep=setup?std::max(cd[Pad],(cost[Pad]-sun)/income):0.;
            const double wait=std::max({cd[k],(price-sun)/income,prep+((setup||lift)?.5:0.)});
            if(wait>35.)continue;
            double val=w[k],best=0.,urgent=0.;
            if(k==Sun){
                val+=w[10]*farms+w[11]*l.farm+w[12]*depth+w[13]*progress+w[14]*cash+
                    w[15]*danger+w[16]*clamp01(worst)+w[17]*rush+w[18]*std::max(0.,farms-11.)+
                    w[67]*a.water;
            }else if(free){
                double spent=0.,gain=0.,timing=0.,protect=0.;
                for(const auto& z:foes){
                    if(z.r!=r||z.mass<=0.||z.back||z.air||z.tunnel)continue;
                    const double dx=z.x-sx;
                    if(dx<-.22)continue;
                    const double need=std::max(0.,z.hp-z.damage);
                    const double raw=spores(z,sx,0.,need,spent);
                    const double use=clamp01(raw/std::max(80.,need));
                    gain+=raw/200.;best=std::max(best,use*z.risk);
                    timing=std::max(timing,z.remaining*clamp01(1.-std::abs(dx-2.95)/3.));
                    if(z.chews&&c>l.last)
                        protect=std::max(protect,z.risk/(1.+std::max(0.,dx)/1.6));
                }
                // Move the ambush farther back as fog shortens the visible
                // runway. A cooldown has value when the row is already safe.
                const double wall=l.wall<0?l.screen():l.wall+.5;
                const double line=a.water?std::max(.5,wall-1.4):
                    std::min(4.8,std::max(1.1,l.clear-1.55));
                val+=w[50]*std::min(2.,gain)+w[51]*best+w[52]*timing+w[53]*protect+
                    w[54]*l.puffs+w[55]*std::abs(sx-line)/4.+w[56]*a.fog+
                    w[66]*memory.traffic[r]+w[69]*danger+w[71]*(l.outermost<0);
                if(a.water){
                    // Save an unobstructed tile for the nut. A sacrificial
                    // mushroom in front is less useful than a protected shot.
                    const bool protectedSite=sx<wall&&wall-sx<=2.55;
                    val+=w[42]*(protectedSite?.82:0.)-w[41]*(sx>=wall?1.5:0.);
                    if(l.wall<0&&std::abs(sx-wall)<.55)val-=w[40];
                    if(l.puffs>=2&&!protectedSite)val-=w[42];
                }
            }else if(k==Tall){
                double caught=0.,riders=0.,support=0.,peak=0.;
                for(int j=std::max(0,c-2);j<c;++j){
                    const int plant=board[9*r+j].kind;
                    if(plant==Sea||plant==Puff)support+=1.;
                }
                for(const auto& z:foes){
                    if(z.r!=r||z.mass<=0.||z.air||z.drive||z.tunnel||z.back)continue;
                    if(!z.chews&&!z.riding&&!z.jumping)continue;
                    if(z.jaw-z.travel(wait)<c+.375)continue;
                    // A jump may have passed its collision frame already.
                    const double reach=(z.jumping?.18:1.)/(1.+.13*z.eta(z.x-sx-.5));
                    caught+=reach*z.mass;
                    if(z.riding)riders+=reach*z.mass;
                    peak=std::max(peak,z.risk*reach);
                }
                best=peak;
                const double alignment=clamp01(1.-std::abs(sx-l.screen())/2.5)*(a.water?1.:.3);
                const double existing=clamp01(l.durability/2600.);
                const double available=clamp01((sun-price+65.)/180.);
                // Water investment is scored even on an empty approach.
                // On land a barrier has to compete using its immediate effect.
                val+=w[40]*a.water+w[41]*alignment+w[42]*std::min(1.5,.5*support)+
                     w[43]*available+w[44]*net+w[45]*std::min(1.5,riders)+w[46]*peak+
                     w[47]*existing+w[48]*std::min(2.,caught)+w[66]*memory.traffic[r];
            }else if(k==Blow){
                double balloons=0.;
                for(const auto& z:foes){
                    if(!z.air||z.mass<=0.||z.x-z.travel(wait+.5)<=z.limit)continue;
                    best=std::max(best,z.risk);balloons+=1.;
                }
                if(balloons<=0.&&visibilityLoss<=0.)continue;
                val+=w[64]*std::min(1.,balloons)+w[65]*best+w[68]*visibilityLoss*net+
                    w[70]*visibilityLoss*cash-1.25*danger;
            }else if(k==Ice){
                if(pendingIce<2.)continue;
                double cold=0.,fast=0.;
                for(const auto& z:foes){
                    if(!z.canSlow||z.mass<=0.||z.x-z.travel(wait+1.)<=z.limit)continue;
                    const double factor=board[9*z.r].water?.72:1.;
                    cold+=z.mass*factor;urgent+=z.risk*factor;
                    best=std::max(best,z.risk);fast+=z.speedRisk*z.mass;
                }
                if(cold<=0.)continue;
                const double reload=clamp01((std::min(cd[Doom],cd[Cherry])-wait)/12.);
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
                const int j=k==Doom?20:30;
                double firstValue=-1e7,laterValue=-1e7;
                const int options=(!lift&&wait<1.&&safety>.14)?2:1;
                for(int option=0;option<options;++option){
                    const double delay=option?1.5:0.;
                    const double fuse=wait+1.+delay;
                    double hits=0.,bulk=0.,special=0.,rows=0.,fast=0.,peak=0.,risk=0.;
                    std::array<double,6> covered{};
                    for(const auto& z:foes){
                        if(z.mass<=0.)continue;
                        const double effect=burn(z,r,sx,a.y,k,fuse);
                        if(effect<=0.)continue;
                        const double value=effect*z.mass;
                        peak=std::max(peak,effect*z.risk);
                        covered[z.r]=std::max(covered[z.r],value);
                        hits+=value;risk+=effect*z.risk;bulk+=effect*z.bulk;
                        if(!z.spore||z.tunnel||z.drive||z.back)special+=value;
                        fast+=value*z.speedRisk;
                    }
                    if(hits<=0.)continue;
                    for(double nRow:covered)rows+=nRow;
                    const double premature=safety*clamp01(1.-peak);
                    const double context=k==Doom?double(a.water):std::min(2.,special);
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
                    // Only defer a shot at an affordable, unlocked location.
                    // An idle water tile still needs its pad before the shot.
                    const double alt=laterValue-waitCost*wait+(setup?w[1]:0.)-
                        w[89]*price*.01*(1.-net)-3.*crush;
                    if(alt>hold){hold=alt;planned=i;}
                }
                if(firstValue<-1e6)continue;
            }
            if(!free){
                const double deficit=std::max(0.,reserve-(sun+income*wait-price))*.01;
                if(k==Sun||k==Ice||k==Blow||k==Squash||k==Tall)
                    val-=w[95]*deficit*clamp01(1.-best);
                val-=w[89]*price*.01*(1.-net);
                if(setup)val+=w[1];
                if(lift)val-=std::max(4.,w[96]);
                if(k!=Sun&&!blast)val-=w[97]*std::max(0.,worst-best);
                val-=waitCost*wait+3.*crush;
            }
            if(can)s[action]=std::max(s[action],val);
            // A late second packet doesn't justify spending the remaining
            // sun on a pad now. Re-evaluate the whole plan after the wait.
            const double late=setup?std::max(0.,wait-prep-1.):0.;
            if((!can||late>0.)&&val+.07*late>hold){
                hold=val+.07*late;planned=i;
            }
        }
    }
    s[0]=hold+w[99];
    // A free spore costs the same half second as waiting, except if it
    // occupies the site reserved by the highest-scoring future purchase.
    for(int k:{Puff,Sea})for(int i=0;i<cells;++i){
        double& bid=s[1+k*54+i];
        if(i!=planned&&bid>-1e6)bid+=hold;
    }
    return s;
}
} // namespace fogtide20
