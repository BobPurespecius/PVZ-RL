// Exact schedule records. This header is included inside the native roof Solver.
// Fields describe a single Path, evaluated by the same battle and resource model.
static constexpr int PLAN_KEYS=1022, PLAN_VARIANTS=4, PLAN_FIELDS=96;
static constexpr int INVESTMENT_KEY=973, CARRY_KEY=1021;
double* planRecords=nullptr;

double breachTime(const Path&path)const {
    double t=60.;
    for(int j=0;j<nz;j++){
        if(z[j].k!=28&&path.hp[j]>.01)
            t=min(t,max(0.,end(path,j)));
    }
    return t;
}

double forecastBank(const Path&path,double t)const {
    int step=clamp(int(floor(t*2.+1e-8)),0,60);
    return max(bank,funds[step]+income(path,step*.5));
}

void recordPlan(int key,int variant,int action,const Path&path)const {
    if(!planRecords)return;
    auto v=planRecords+(key*PLAN_VARIANTS+variant)*PLAN_FIELDS;
    fill_n(v,PLAN_FIELDS,0.);
    const auto r=risk(path);
    const double last=path.n?path.at[path.n-1]+.5:.5;
    const double breach=breachTime(path);
    // The forecast cannot execute a later deployment after a predicted terminal.
    // Always retain legal single operations, which can be the only alternatives.
    if(path.n&&path.at[path.n-1]>0.&&breach<path.at[path.n-1])return;
    v[0]=1.;v[1]=action;v[2]=path.n;v[3]=path.spend;v[4]=last;
    v[5]=r.left;v[6]=r.mass;v[7]=r.urgent;v[8]=r.assets;v[9]=score(r);
    v[10]=breach;v[11]=forecastBank(path,30.)-path.spend;
    v[12]=forecastBank(path,last)-path.spend;
    v[13]=income(path,30.);v[14]=nz;
    for(int j=0;j<path.n;j++){
        v[16+2*j]=path.acts[j];v[17+2*j]=path.at[j];
    }
    for(int k=0;k<nc;k++){
        v[26+k]=max(0.,path.cd[k]-30.);
        v[34+k]=max(0.,path.cd[k]-last);
    }
    // Per-row consequences at common 10- and 30-second horizons.
    // Row fields: residual enemies, residual HP, earliest breach, firepower
    // at 10s / 30s, producers, unoccupied bases, umbrella plants at 30s.
    for(int row=0;row<6;row++)v[42+8*row+2]=60.;
    for(int j=0;j<nz;j++){
        if(z[j].k==28||path.hp[j]<=.01)continue;
        auto lane=v+42+8*z[j].r;
        lane[0]+=1.;lane[1]+=path.hp[j];
        lane[2]=min(lane[2],max(0.,end(path,j)));
    }
    bool base[54]{},upper[54]{};
    auto count=[&](int id,int cell,double born){
        auto lane=v+42+8*(cell/9);
        if(id==33||id==16){
            if(born<=30.&&path.potEnd[cell]>30.)base[cell]=true;
            return;
        }
        double untilLost=until(path,cell);
        if(id==32||id==39){
            double power=id==39?2.:1.;
            if(born<=10.&&untilLost>10.)lane[3]+=power;
            if(born<=30.&&untilLost>30.)lane[4]+=power;
        }
        if(born>30.||untilLost<=30.)return;
        upper[cell]=true;
        if(id==1||id==9)lane[5]+=1.;
        if(id==37)lane[7]+=1.;
    };
    for(int j=0;j<np;j++){
        const auto plant=plants+5*j;
        if(int(plant[1])==path.removed&&int(plant[0])==path.removeType)continue;
        count(int(plant[0]),int(plant[1]),0.);
    }
    for(int j=0;j<path.n;j++){
        const int a=path.acts[j]-1;
        count(c[a/54].id,a%54,path.at[j]);
    }
    for(int i=0;i<nr*9;i++)if(base[i]&&!upper[i])v[42+8*(i/9)+6]+=1.;
}

// Future investments are not restricted to the defense search's currently
// threatened rows. All enduring roof cards share the same exact simulator.
void investmentAlternatives(const Path&wait,const vector<Job>&jobs)const {
    if(!planRecords||wait.n)return;
    for(int k=0;k<nc;k++){
        const int id=c[k].id;
        const bool producer=id==1||id==9;
        if(!producer&&id!=32&&id!=39&&id!=37)continue;
        if(c[k].cool>30.||forecastBank(wait,30.)<c[k].cost)continue;
        for(int row=0;row<nr;row++){
            // If this investment is immediately available in this lane, the
            // direct root and its complete defensive continuation already
            // exist. Otherwise offer the earliest funded future alternative.
            if(!producer&&c[k].cost<=bank&&c[k].cool<=0.){
                bool current=false;
                for(int i=9*row;i<9*(row+1);i++)if(available(wait,k,i))current=true;
                if(current)continue;
            }
            bool found=false;Path best{};
            double bestBreach=-1.,bestGain=-1e9,bestRisk=1e9,bestLifetime=-1.;
            for(int col=0;col<9;col++){
                const int cell=row*9+col;
                Path path=wait;
                if(!add(path,{k,cell}))continue;
                double last=path.at[path.n-1],breach=breachTime(path);
                if(breach<last)continue;
                double living=min(60.,until(path,cell));
                if(living<=last)continue;
                double safe=min(30.,breach),gain=producer?income(path,30.):0.;
                double danger=score(risk(path));
                bool better=!found||safe>bestBreach;
                if(found&&safe==bestBreach){
                    if(gain!=bestGain)better=gain>bestGain;
                    else if(danger!=bestRisk)better=danger<bestRisk;
                    else if(living!=bestLifetime)better=living>bestLifetime;
                    else if(path.spend!=best.spend)better=path.spend<best.spend;
                    else better=path.time<best.time;
                }
                if(better){
                    best=path;bestBreach=safe;bestGain=gain;bestRisk=danger;
                    bestLifetime=living;found=true;
                }
            }
            if(!found)continue;
            int key=INVESTMENT_KEY+6*k+row;
            recordPlan(key,0,0,best);
            auto protectedInvestment=complete(best,jobs);
            recordPlan(key,1,0,protectedInvestment.p);
        }
    }
}
