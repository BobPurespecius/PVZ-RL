// Fixed night and fog decks. Values model purchases, including their setup
// moves. Only visible plants and enemies enter the combat and income estimates.
namespace low21 {
enum Role { SunCap, Timid, Puff, Sea, Fume, Star, Mine, Squash, Ice,
            Doom, Grave, Blow, Kelp, Pad };

int previousTick = -1;
std::array<int,54> age{}, previous{};
std::array<double,6> recent{};
double airMemory = 0.;
#ifdef PVZ_FOG_CONTROL
std::array<double,6> exposed{};
#endif
void reset() {
#ifdef PVZ_FOG_CONTROL
    exposed.fill(0.);
#endif
    previousTick = -1;
    previous.fill(-1);
    age.fill(0);
    recent.fill(0.);
    airMemory = 0.;
}

using dark20::rays;
using dark20::splash;
using dark20::mushroom;
#ifdef PVZ_FOG_CONTROL
struct EnemyView : dark20::EnemyView { bool cold=false,canFreeze=false,inWater=false; };
#else
struct EnemyView : dark20::EnemyView { bool cold=false; };
#endif

// Plant::UpdateScaredyShroom tests the hurt box against a 120-pixel circle
// centred on the LEFT of the cell at y + 20. The two adjacent rows count.
// Approximate the time to the first overlap by projecting visible movement.
void anticipate(std::array<double,54>& clear,const std::array<double,6>& y,
                int rows,int row,double left,double right,double top,double bottom,double vx) {
    for(int r=std::max(0,row-1);r<=std::min(rows-1,row+1);++r){
        const double py=y[r]-20.;
        const double dy=py-std::clamp(py,top,bottom);
        if(std::abs(dy)>120.)continue;
        const double span=std::sqrt(std::max(0.,14400.-dy*dy));
        for(int c=0;c<9;++c){
            const double px=LAWN_XMIN+80.*c;
            double& seconds=clear[9*r+c];
            if(left<=px+span&&right>=px-span)seconds=0.;
            else if(left>px+span&&vx<0.)seconds=std::min(seconds,(px+span-left)/vx);
            else if(right<px-span&&vx>0.)seconds=std::min(seconds,(px-span-right)/vx);
        }
    }
}

// One long-range spore only hits one target. Debit the firing time of
// nearer targets from this shooter's remaining unobstructed window.
double longFire(double window,double dx,double speed,double need,double& spent) {
    if(dx<=0.||need<=0.)return 0.;
    const double end=std::min(window,dx/speed);
    const double available=std::max(0.,end-spent-.58-dx/4.16);
    const double damage=std::min(need,available*20./1.43);
    spent+=damage*(1.43/20.);
    return damage;
}

TVScores scores(Board& b,const TVWeights& w) {
    TVScores bids; bids.fill(-1e7); bids[0]=0.;
    if(previousTick<0||b.mMainCounter<previousTick)reset();
    const int elapsed=previousTick<0?0:b.mMainCounter-previousTick;
    previousTick=b.mMainCounter;
    const bool fog=b.StageHasFog();
    const int rows=b.StageHasPool()?6:5;
    constexpr std::array<int,10> nightDeck{Timid,SunCap,Puff,Fume,Grave,Mine,Squash,Star,Ice,Doom};
#ifdef PVZ_FOG_CONTROL
    constexpr std::array<int,10> fogDeck{SunCap,Puff,Doom,Pad,Sea,Star,Blow,Ice,Timid,Kelp};
#else
    constexpr std::array<int,10> fogDeck{SunCap,Puff,Fume,Pad,Sea,Star,Blow,Squash,Timid,Kelp};
#endif
    const auto& role=fog?fogDeck:nightDeck;
    std::array<int,54> top;top.fill(-1);
    std::array<double,54> hp{},spent{},clear{};clear.fill(100.);
    std::array<bool,54> pad{},armed{},mist{},used{},standing{};
    std::array<double,14> count{};
    std::array<double,6> lane{},crowd{},puffs{},fumes{},money{},cover{},y{},timid{},firing{};
    std::array<double,10> cd{},cost{};
    std::array<bool,10> ready{};
    int hidden=0,units=0,big=0;
    for(int r=0;r<rows;++r){
        y[r]=b.GridToPixelY(0,r)+40.;
        for(int c=0;c<9;++c){
            mist[9*r+c]=fog&&Fogged(b,r,c);
            hidden+=mist[9*r+c];
        }
    }
    for(auto p:b.mPlants){
        const int r=p->mRow,c=p->mPlantCol;
        if(r<0||r>=rows||c<0||c>=9)continue;
        const int i=r*9+c;
        if(mist[i]||p->mDead)continue;
        const int slot=PlantKind(p->mSeedType);
        if(slot<0||slot>=10)continue;
        const int k=role[slot];
        ++count[k];
        if(k==Pad){pad[i]=true;continue;}
        ++units;
        top[i]=k;hp[i]=p->mPlantHealth;
        armed[i]=p->mState==STATE_POTATO_ARMED;
        if(k==SunCap&&p->mState==STATE_SUNSHROOM_BIG)++big;
        if(k==SunCap)++money[r];
        if(k==Timid){
            ++timid[r];
            standing[i]=p->mState==STATE_READY;
            if(standing[i])++firing[r];
        }
        if(k==Puff||k==Sea)++puffs[r];
        if(k==Fume)++fumes[r];
    }
#ifdef PVZ_FOG_CONTROL
    if(fog)for(double& loss:exposed)loss*=std::exp(-elapsed/1350.);
#endif
    for(int i=0;i<54;++i){
#ifdef PVZ_FOG_CONTROL
        // An observed break in the cheap screen is informative even if the
        // threat is no longer visible. A cell disappearing in mist is not.
        if(fog&&!mist[i]&&previous[i]!=top[i]&&
           (previous[i]==Puff||previous[i]==Timid||previous[i]==SunCap))
            exposed[i/9]=1.;
#endif
        age[i]=top[i]==previous[i]?age[i]+elapsed:std::min(elapsed,kStep);
        previous[i]=top[i];
    }
    bool playable=false;
    for(int j=0;j<10;++j){
        auto& card=b.mSeedBank->mSeedPackets[j];
        cd[j]=CoolingTicks(card)*.01;
        cost[j]=b.GetCurrentPlantCost(card.mPacketType,card.mImitaterType);
        ready[j]=card.CanPickUp();
        playable|=ready[j];
    }
    double air=0.,nearestAir=12.;
    std::vector<EnemyView> visible;
    for(auto z:b.mZombies){
        const int r=z->mRow;
        if(r<0||r>=rows)continue;
        const double x=ZombieX(*z);
        if(fog&&Fogged(b,r,std::clamp(int(x),0,8)))continue;
        const auto box=z->GetZombieRect();
        if(box.mX>WIDE_BOARD_WIDTH||!LiveZombie(*z))continue;
        if(!CanBreach(*z)||z->IsTangleKelpTarget()||z->mBlowingAway||!z->EffectedByDamage(127U)){
            anticipate(clear,y,rows,r,box.mX,box.mX+box.mWidth,box.mY,box.mY+box.mHeight,0.);
            continue;
        }
        EnemyView v{};
        auto& t=v.t;
        const auto phase=z->mZombiePhase;
        v.airborne=phase==PHASE_BALLOON_FLYING;
        v.cold=z->CanBeChilled()&&!z->IsMovingAtChilledSpeed();
#ifdef PVZ_FOG_CONTROL
        if(fog){v.canFreeze=z->CanBeFrozen();v.inWater=z->mInPool;}
#endif
        v.diving=phase==PHASE_SNORKEL_WALKING_IN_POOL;
        v.backwards=z->IsWalkingBackwards();
        v.spore=z->EffectedByDamage(9U);
        v.squash=z->EffectedByDamage(13U);
        v.kelp=z->EffectedByDamage(5U);
        if(v.airborne){air+=1.;nearestAir=std::min(nearestAir,x);}
        t.r=r;t.x=x;
        t.ground=z->EffectedByDamage(1U)&&!v.diving;
        t.eating=z->mIsEating;
        t.limit=tvBreach(*z);
        t.drive=z->mZombieType==ZOMBIE_ZAMBONI||z->mZombieType==ZOMBIE_CATAPULT;
        const bool direct=t.drive||v.airborne||v.diving||phase==PHASE_DOLPHIN_RIDING||
                          phase==PHASE_POLEVAULTER_IN_VAULT||phase==PHASE_DOLPHIN_IN_JUMP;
        double speed=direct?ZombieSpeed(*z):
            std::abs(WalkMotion(*z,b.mApp->ReanimationTryToGet(z->mBodyReanimID),
                                !z->ZombieNotWalking()).mean)*100./80.;
        if(speed<.035)speed=.475*ZombieSpeed(*z);
        t.v=std::clamp(speed,.055,.75);
        v.shield=std::max(0,z->mShieldHealth);
        t.hp=std::max(1,z->mBodyHealth-z->mBodyMaxHealth/3+1)+std::max(0,z->mHelmHealth)+v.shield;
        t.left=box.mX;t.right=box.mX+box.mWidth;
        t.top=box.mY;t.bottom=box.mY+box.mHeight;
        const double back=(phase==PHASE_POLEVAULTER_POST_VAULT||phase==PHASE_POLEVAULTER_PRE_VAULT||
            phase==PHASE_DOLPHIN_WALKING_IN_POOL||z->mZombieType==ZOMBIE_FOOTBALL)?60.:0.;
        t.squashMin=x-CellX(t.right+20.+back);
        t.squashMax=x-CellX(t.left-25.-(t.eating?110.:70.));
        if(phase==PHASE_POLEVAULTER_PRE_VAULT)t.squashMax=x-CellX(t.left+20.);
        anticipate(clear,y,rows,r,t.left,t.right,t.top,t.bottom,t.v*(v.backwards?80.:-80.));
        ++crowd[r];
        visible.push_back(v);
    }
    const double decay=std::exp(-elapsed*.00065);
    airMemory=std::max(air>0.?1.:0.,airMemory*std::exp(-elapsed*.00012));
    for(int r=0;r<rows;++r)recent[r]=std::max(recent[r]*decay,clamp01(crowd[r]/3.));
    if(!playable)return bids;
    std::sort(visible.begin(),visible.end(),[](const auto& a,const auto& b){return a.t.x<b.t.x;});
    double worst=0.,pressure=0.;
    const int cells=9*rows;
    for(auto& v:visible){
        auto& t=v.t;const int r=t.r;
        for(int i=0;i<cells;++i){
            const int k=top[i],pr=i/9;
            if(k<0)continue;
            const double dx=t.x-(i%9+.5);
            if(k==Star&&t.ground)t.damage+=20.*rays(i,t,0.,y)*w[69]/(1.+.22*(crowd[r]-1.));
            if(k==Doom&&splash(t,LAWN_XMIN+80.*(i%9+.5),y[pr],
                  std::max(0.,1.-age[i]*.01),true))t.damage+=1800.;
            if(k==Blow&&v.airborne)t.damage+=1800.;
            if(pr!=r||v.airborne)continue;
            if(!used[i]&&((k==Squash&&v.squash&&dx>=t.squashMin)||
               (k==Mine&&dx>-.25&&(armed[i]||(dx-.58)/t.v>15.7-age[i]*.01))||
               (k==Kelp&&v.kelp&&dx>-.42))){
                t.damage+=1800.;used[i]=true;
            }
            if(k==Fume&&v.spore){
                const double body=t.hp-v.shield;
                const double dmg=w[91]*mushroom(t,dx,true,body,spent[i]);
                t.damage+=dmg;
                if(dmg>=body-.01)t.damage+=v.shield;
            }
            if(!t.drive&&dx>-.1&&k<=Star)
                t.delay+=std::min(3.,hp[i]/100.)/std::max(1.,crowd[r]*.6);
        }
        if(v.spore)for(int i=r*9;i<r*9+9;++i)
            if(top[i]==Puff||top[i]==Sea)
                t.damage+=w[92]*mushroom(t,t.x-(i%9+.5),false,t.hp-t.damage,spent[i]);
        if(t.ground)for(int i=r*9;i<r*9+9;++i)
            if(top[i]==Timid&&standing[i])
                t.damage+=w[85]*longFire(clear[i],t.x-(i%9+.5),t.v,t.hp-t.damage,spent[i]);
        const double eta=std::max(0.,(t.x-t.limit-w[90])/t.v+t.delay);
        const double need=clamp01((t.hp-t.damage)/std::max(80.,t.hp));
        t.remaining=need;
        t.risk=need*(1./(1.+eta/11.)+w[87]/(1.+eta*eta/25.))*
               (1.+w[88]*std::min(2.,t.hp/600.)+w[89]*clamp01(t.v/.45));
        if(v.backwards)t.risk*=.22;
        if(v.airborne)t.risk*=.4;
        lane[r]=std::max(lane[r],t.risk);
        pressure+=t.risk;worst=std::max(worst,t.risk);
    }
    for(int r=0;r<rows;++r){
        cover[r]=fumes[r]+.50*puffs[r]+1.6*firing[r];
        for(int i=0;i<cells;++i)if(top[i]==Star){
            TVThreat entrant{r,9.3,.16};
            cover[r]+=.085*rays(i,entrant,0.,y);
        }
    }
    // Sun-shrooms yield 15 while small, then 25. A visible mature cap
    // changes the income estimate without accessing its internal sun timer.
    const double producers=count[SunCap],power=count[Fume]+count[Star]+.52*count[Timid];
    const double supply=std::max(.05,1.03*big+.62*(producers-big));
    const double net=clamp01(supply/8.),dense=units/double(cells);
    const double progress=double(b.mCurrentWave)/std::max(1,b.mNumWaves);
    const double cash=b.mSunMoney+b.CountSunBeingCollected();
    const double fogFraction=double(hidden)/cells;
    const double rush=clamp01(pressure/2.);
    const double reserve=std::max(0.,w[18]*net+w[20]*clamp01(worst)+w[98]*airMemory);
    double hold=0.;int planned=-1;
    for(int i=0;i<cells;++i){
        const int r=i/9,c=i%9,old=top[i];
        const bool water=b.IsPoolSquare(c,r),lay=water&&!pad[i],lift=old>=0;
        const bool grave=!fog&&b.GetGraveStoneAt(c,r);
        const double sx=c+.5,depth=c/8.;
        if(lift&&(kFirstShovel+i>=kActions||!Legal(b,kFirstShovel+i)))continue;
        if(!mist[i]&&b.IsIceAt(c,r))continue;
        double danger=0.,reach=0.,weak=0.,screen=0.,front=0.;
        for(int cc=0;cc<9;++cc){
            const int at=9*r+cc;
            if(cc>c&&(top[at]==Puff||top[at]==Sea||top[at]==Fume))
                screen+=std::min(1.,hp[at]/300.);
            if(cc<c&&top[at]==Timid&&standing[at])
                front=std::max(front,clamp01((cc+5.-c)/3.));
        }
        for(auto& v:visible){
            auto& t=v.t;
            if(t.r!=r||v.airborne)continue;
            const double dx=t.x-sx;
            if(dx>-.38)danger=std::max(danger,(.3+.7*t.remaining)/(1.+std::max(0.,dx)/1.4));
        }
        for(int rr=0;rr<rows;++rr){
            TVThreat entrant{rr,9.3,.16};
            const double part=rays(i,entrant,0.,y)/10.;
            reach+=part/(1.+.34*cover[rr]);
            weak+=part*(lane[rr]+.16*recent[rr]);
        }
        for(int j=0;j<10;++j){
            const int k=role[j],act=j*54+1+i;
            if(k==Pad){
                // A pad is evaluated as the first move of a funded purchase.
                continue;
            }
            const bool free=k==Puff||k==Sea;
            const bool aquatic=k==Sea||k==Kelp;
            const bool support=lay&&!aquatic;
            const bool economy=k==SunCap;
            if((k==Grave)!=grave||(aquatic&&!lay)||(k==Mine&&water)||(free&&(!ready[j]||lift||support)))continue;
            if(lift&&(old==k||old>Star||economy||k==Grave||k==Mine||aquatic))continue;
            if(support&&(economy||k==Blow||k==Ice))continue;
            const int first=lift?kFirstShovel+i:support?3*54+1+i:act;
            const int packet=support?3:j;
            // In mist only the current public action mask is available.
            // Never probe future placement legality for hidden cells.
            if(!lift&&mist[i]&&!ready[packet])continue;
            const bool can=lift||(ready[packet]&&Legal(b,first));
            if(!can&&(mist[i]||ready[packet]||
               b.CanPlantAt(c,r,kSeeds[packet])!=PlantingReason::PLANTING_OK))continue;
            const double price=cost[j]+(support?cost[3]:0.);
            const double prep=support?std::max(cd[3],(cost[3]-cash)/supply):0.;
            const double delay=std::max({cd[j],(price-cash)/supply,prep+(lift?.5:0.)+(support?.5:0.)});
            // Do not shovel on credit. A recovery card must already be available.
            if(lift&&(!ready[j]||support))continue;
            const double energy=std::max(0.,cash+supply*delay-price);
            double score=w[free?Puff:k],gain=0.,urgent=0.,direct=0.,focus=0.,mass=0.;
            double best=0.,contact=0.,shield=0.,fired=0.;
            if(!economy&&k!=Grave&&k!=Blow){
                for(auto& v:visible){
                    const auto& t=v.t;
                    if(k!=Star&&k!=Ice&&k!=Doom&&t.r!=r)continue;
                    const double dx=t.x-sx-std::max(0.,delay-(t.eating?t.delay:0.))*t.v;
                    const double need=std::max(0.,t.hp-t.damage);
                    double useful=0.;
                    if(k==Timid){
                        if(!t.ground||dx<=0.)continue;
                        const double raw=longFire(clear[i]-delay,dx,t.v,need,fired);
                        gain+=raw/200.;
                        useful=clamp01(raw/std::max(80.,need));
                    }else if(free||k==Fume){
                        if(!v.spore||dx<=0.)continue;
                        const double raw=mushroom(t,dx,k==Fume,need,fired);
                        useful=clamp01(raw/std::max(80.,need));
                        if(k==Fume&&v.shield>0.)shield+=useful*clamp01(v.shield/450.);
                        gain+=std::min(2.,raw/200.);
                        direct=std::max(direct,clamp01(1.-std::abs(dx-(free?2.9:3.9))/3.)*t.remaining);
                        if(dx<1.2)contact=std::max(contact,t.risk);
                    }else if(k==Star){
                        if(!t.ground)continue;
                        const double raw=std::min(need,20.*rays(i,t,delay,y));
                        useful=clamp01(raw/std::max(80.,need));
                        gain+=raw/200.;
                        if(t.r!=r){
                            const double dy=std::abs((y[t.r]-y[r])/80.+.20);
                            direct+=t.remaining*std::max({0.,1.-std::abs(dx-1.732*dy)/1.5,1.-std::abs(dx)/.75});
                        }
                    }else if(k==Mine&&!v.airborne&&dx>0.){
                        const double eta=(dx-.58)/t.v;
                        useful=clamp01((eta-14.)/3.)/(1.+std::max(0.,eta-16.)/18.);
                    }else if(k==Squash&&v.squash&&dx>=t.squashMin){
                        const double gap=std::max(0.,dx-t.squashMax);
                        useful=1./(1.+gap*.20/t.v);
                        contact=std::max(contact,clamp01(1.-std::abs(dx-.55)*.65)*t.remaining);
                    }else if(k==Kelp&&v.kelp&&dx>-.45){
                        useful=1./(1.+std::max(0.,dx-.50)*.45);
                        contact=std::max(contact,clamp01(1.-std::abs(dx-.5))*t.remaining);
                    }else if(k==Doom){
                        if(std::abs(t.r-r)>3)continue;
                        useful=splash(t,LAWN_XMIN+80.*sx,y[r],delay+1.,true)?1.:0.;
                        if(useful>0.)direct+=clamp01(t.hp/500.);
                    }else if(k==Ice){
                        // One second of activation, then simultaneous global
                        // control. Value the extra volleys the board can fire.
                        if(!v.cold||t.x-t.v*(delay+1.)<=t.limit)continue;
#ifdef PVZ_FOG_CONTROL
                        if(fog){
                            // HitIceTrap chills fliers, but does not ground
                            // them. Count the short freeze only when applicable.
                            const double freeze=v.canFreeze?(v.inWater?3.:5.):0.;
                            const double time=std::max(0.,(t.x-t.limit)/t.v-delay-1.);
                            const double extra=freeze+.55*std::min(20.-freeze,time);
                            useful=v.airborne?.18:clamp01(extra/8.);
                            direct+=useful*std::min(1.,t.hp/350.)*(.25+.75*t.remaining);
                            if(t.ground&&!v.airborne)
                                gain+=std::min(need,extra*cover[t.r]*(20./1.43))/200.;
                        }else{
#endif
                        useful=1.;
                        direct+=std::min(1.,t.hp/350.)*(.25+.75*t.remaining);
                        gain+=std::min(need,85.*cover[t.r])/200.;
#ifdef PVZ_FOG_CONTROL
                        }
#endif
                    }
                    const double impact=t.risk*useful;
                    best=std::max(best,impact);
                    urgent+=impact;
                    mass+=useful*t.remaining;
                    focus=std::max(focus,useful*t.remaining);
                }
            }
            if(economy){
                score+=w[28]*producers+w[29]*money[r]+w[30]*progress+w[31]*depth+
                    w[32]*danger+w[33]/(1.+c)+w[34]*lane[r]+w[35]*std::min(8.,power)+
                    w[36]*clamp01(worst)+w[96]*net*dense+w[95]/(1.+producers);
            }else if(k==Timid){
                const double crouch=clamp01(1.-(clear[i]-delay)/8.);
                score+=w[3]/(1.+2.5*timid[r]+.18*cover[r])+w[13]*depth+
                    w[55]*std::min(1.6,gain)+w[71]*crouch+w[72]*best+
                    w[74]*clamp01(screen)+w[77]*timid[r]+w[80]*count[Timid];
            }else if(free){
                const double rowCount=puffs[r]+.5*fumes[r];
                score+=w[37]*std::min(2.,gain)+w[38]*best+w[39]*contact+w[40]*direct+
                    w[41]*danger+w[42]*rowCount+w[43]/(1.+cover[r])+w[44]*std::abs(depth-.60)+
                    w[45]*dense+w[46]*front+w[47]*recent[r]+w[94]*mist[i];
            }else if(k==Fume){
                score+=w[48]*std::min(3.,gain)+w[49]*direct+w[50]*urgent+w[51]*danger+
                    w[52]*mass+w[53]/(1.+cover[r])+w[54]*std::abs(depth-.41)+
                    w[56]*fumes[r]+w[57]*shield;
            }else if(k==Star){
                score+=w[58]*reach+w[59]*direct+w[60]*std::min(5.,gain)+w[61]*urgent+
                    w[62]*water+w[63]*depth+w[64]*danger+w[65]*net+w[66]*count[Star]/(count[Star]+6.)+
                    w[67]*std::abs(r-(rows-1)*.5)+w[68]*weak;
            }else if(k==Grave){
                score+=w[81]*net+w[32]*danger+w[31]*depth*.45;
            }else if(k==Blow){
                score+=w[82]*std::min(1.,air)+w[83]*fogFraction*net+w[84]*fogFraction*clamp01(cash/300.)+
                    2.4*air/(1.+nearestAir*nearestAir*.05)-danger;
            }else if(k==Ice){
#ifdef PVZ_FOG_CONTROL
                // Blover retains its own coefficients. Sharing the air
                // priority with Ice would spend the balloon defence budget.
                if(fog)score+=w[53]*std::min(8.,direct)+w[54]*std::min(4.,urgent)+
                    w[56]*std::min(4.,gain)+w[57]*best+w[32]*danger;
                else
#endif
                score+=w[99]*std::min(8.,direct)+w[83]*std::min(4.,urgent)+
                    w[84]*std::min(4.,gain)+w[82]*best+w[32]*danger;
            }else{
                if(k==Mine)score+=w[70]*focus+w[93]*mass;
                else if(k==Squash||k==Kelp)
                    score+=w[73]*best+w[75]*contact+w[76]*focus+w[93]*mass;
                else score+=w[78]*urgent+w[79]*best+w[86]*mass+w[93]*direct;
            }
#ifdef PVZ_FOG_CONTROL
            if(fog){
                // Price the one-use lily and long-lived crater created by
                // Doom. Native CanPlantAt/Legal enforce the actual lifetime.
                if(k==Doom)score+=w[4]*water+w[51]*(1.-depth)*(1.-progress);
                if(k==Timid)score+=w[7]*water;
                if(k==Puff||k==Timid){
                    const double vertical=r/double(rows-1)-.5;
                    score+=w[48]*vertical/(1.+cover[r])+w[49]*exposed[r];
                }
                if(support)score+=w[50]*clamp01((price-cash)/75.);
                if(k==Blow&&air>0.)score+=w[52]/(1.+std::max(0.,nearestAir));
            }
#endif
            if(!free){
                const double debt=std::max(0.,reserve-energy)/100.;
                score-=delay*(w[15]+w[16]*clamp01(worst)+w[17]/(1.+producers));
                score-=w[19]*debt+price/125.*(w[21]/(1.+producers)+w[22]*std::max(0.,worst-best));
                score+=w[23]*rush*(k==Star||k==Fume);
                if(lift)score-=w[24]+w[25]*(old!=Puff&&old!=Sea);
                if(support)score-=w[26];
            }
            if(can)bids[first]=std::max(bids[first],score);
            else if(!free&&score>hold){hold=score;planned=i;}
        }
    }
    bids[0]=hold+w[14]+w[97]*rush;
    // Free planting advances the same half second as a wait, retaining the
    // purchase option unless it would occupy the intended destination.
    for(int j=0;j<10;++j)if(role[j]==Puff||role[j]==Sea)
        for(int i=0;i<cells;++i){
            auto& value=bids[1+54*j+i];
            if(value>-1e6&&i!=planned)value+=hold*w[27];
        }
    return bids;
}
} // namespace low21
