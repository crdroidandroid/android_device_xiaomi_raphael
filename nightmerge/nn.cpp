// Runs the 8-bit denoiser (graph.txt, w.bin) on the DSP through NNAPI.
#include <NeuralNetworks.h>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cmath>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <fstream>
#include <sstream>
#include <algorithm>
#include <chrono>
using namespace std; typedef vector<uint8_t> V;
#define CK(x) do{int r_=(x);if(r_){printf("%s = %d\n",#x,r_);exit(1);}}while(0)
static double now(){return chrono::duration<double,milli>(chrono::steady_clock::now().time_since_epoch()).count();}
struct Op{string t,o,a,b;int ci=0,co=0,s=1,relu=0,zo=0,zw=0;float so=0,sw=0;V w;vector<int32_t> bias;};
struct B{uint32_t h,w,c;float s;int z;V d;};
static map<string,B> bl; static vector<Op> ops; static ANeuralNetworksDevice*dev,*dsp;
struct Seg{vector<Op*> o;vector<string> in,out;ANeuralNetworksModel*m;ANeuralNetworksCompilation*c;ANeuralNetworksBurst*b=0;ANeuralNetworksDevice*dev;};
static void build(Seg&g){
  set<string> made,need; for(auto o:g.o) made.insert(o->o);
  for(auto o:g.o) for(auto&s:{o->a,o->b}) if(s.size()&&!made.count(s)&&!need.count(s)){need.insert(s);g.in.push_back(s);}
  for(auto o:g.o){bool u=o->o=="e";for(auto&p:ops) if(find(g.o.begin(),g.o.end(),&p)==g.o.end()&&(p.a==o->o||p.b==o->o)) u=true; if(u) g.out.push_back(o->o);}
  CK(ANeuralNetworksModel_create(&g.m)); uint32_t n=0; map<string,uint32_t> id;
  auto opn=[&](int t,vector<uint32_t> d,float s,int z){ANeuralNetworksOperandType q{t,uint32_t(d.size()),d.data(),s,z};CK(ANeuralNetworksModel_addOperand(g.m,&q));return n++;};
  auto i32=[&](int32_t v){auto i=opn(ANEURALNETWORKS_INT32,{},0,0);CK(ANeuralNetworksModel_setOperandValue(g.m,i,&v,4));return i;};
  auto blob=[&](const string&s){if(!id.count(s)){auto&b=bl[s];id[s]=opn(ANEURALNETWORKS_TENSOR_QUANT8_ASYMM,{1,b.h,b.w,b.c},b.s,b.z);}return id[s];};
  for(auto&s:g.in) blob(s);
  for(auto o:g.o){ vector<uint32_t> i{blob(o->a)}; int t;
    if(o->t=="conv"){ auto f=opn(ANEURALNETWORKS_TENSOR_QUANT8_ASYMM,{uint32_t(o->co),3,3,uint32_t(o->ci)},o->sw,o->zw);CK(ANeuralNetworksModel_setOperandValue(g.m,f,o->w.data(),o->w.size()));
      auto b=opn(ANEURALNETWORKS_TENSOR_INT32,{uint32_t(o->co)},o->sw*bl[o->a].s,0);CK(ANeuralNetworksModel_setOperandValue(g.m,b,o->bias.data(),o->bias.size()*4)); i.push_back(f);i.push_back(b);
      for(int v:{1,1,1,1,o->s,o->s,o->relu}) i.push_back(i32(v)); t=ANEURALNETWORKS_CONV_2D; }
    else if(o->t=="up"){ i.push_back(i32(bl[o->o].w));i.push_back(i32(bl[o->o].h));auto f=opn(ANEURALNETWORKS_BOOL,{},0,0);bool no=false;CK(ANeuralNetworksModel_setOperandValue(g.m,f,&no,1));i.push_back(f);t=ANEURALNETWORKS_RESIZE_NEAREST_NEIGHBOR; }
    else { i.push_back(blob(o->b));i.push_back(i32(3));t=ANEURALNETWORKS_CONCATENATION; }
    uint32_t r=blob(o->o);CK(ANeuralNetworksModel_addOperation(g.m,t,i.size(),i.data(),1,&r)); }
  vector<uint32_t> a,b;for(auto&s:g.in)a.push_back(id[s]);for(auto&s:g.out)b.push_back(id[s]);
  CK(ANeuralNetworksModel_identifyInputsAndOutputs(g.m,a.size(),a.data(),b.size(),b.data()));CK(ANeuralNetworksModel_finish(g.m));
  vector<uint8_t> sup(g.o.size()); CK(ANeuralNetworksModel_getSupportedOperationsForDevices(g.m,&g.dev,1,(bool*)sup.data())); string no; for(size_t i=0;i<sup.size();i++) if(!sup[i]) no+=" "+g.o[i]->t+":"+g.o[i]->o;
  if(no.size()){printf("chip refuses:%s\n",no.c_str());exit(3);}
  CK(ANeuralNetworksCompilation_createForDevices(g.m,&g.dev,1,&g.c));CK(ANeuralNetworksCompilation_setPreference(g.c,ANEURALNETWORKS_PREFER_SUSTAINED_SPEED));CK(ANeuralNetworksCompilation_finish(g.c)); CK(ANeuralNetworksBurst_create(g.c,&g.b));
}
static double chipms; static void run(Seg&g){ const double t_=now(); ANeuralNetworksExecution*e;CK(ANeuralNetworksExecution_create(g.c,&e));
  for(size_t i=0;i<g.in.size();i++){auto&d=bl[g.in[i]].d;CK(ANeuralNetworksExecution_setInput(e,i,0,d.data(),d.size()));} for(size_t i=0;i<g.out.size();i++){auto&d=bl[g.out[i]].d;CK(ANeuralNetworksExecution_setOutput(e,i,0,d.data(),d.size()));}
  CK(ANeuralNetworksExecution_burstCompute(e,g.b));ANeuralNetworksExecution_free(e); chipms+=now()-t_; }
static bool load(istream&&f,istream&&wb,uint32_t W,uint32_t H){ // graph.txt + w.bin for this tile size
  string l;
  while(getline(f,l)){istringstream s(l);Op o;s>>o.t>>o.o;if(o.t=="in"){B b{H,W,0,0,0,{}};s>>b.c>>b.s>>b.z;bl[o.o]=b;continue;} s>>o.a;auto a=bl[o.a];
    if(o.t=="conv"){s>>o.ci>>o.co>>o.s>>o.relu>>o.so>>o.zo>>o.sw>>o.zw;o.w.resize(o.co*9*o.ci);o.bias.resize(o.co);wb.read((char*)o.w.data(),o.w.size());wb.read((char*)o.bias.data(),o.co*4);if(!wb||a.c!=(uint32_t)o.ci){puts("bad model file");return false;}bl[o.o]=B{a.h/o.s,a.w/o.s,(uint32_t)o.co,o.so,o.zo,{}};}
    else if(o.t=="up")bl[o.o]=B{a.h*2,a.w*2,a.c,a.s,a.z,{}}; else{s>>o.b;bl[o.o]=B{a.h,a.w,a.c+bl[o.b].c,a.s,a.z,{}};} ops.push_back(o);}
  for(auto&b:bl)b.second.d.resize(size_t(b.second.h)*b.second.w*b.second.c); return ops.size()>0; }
static bool load(const string&d,uint32_t W,uint32_t H){return load(ifstream(d+"/graph.txt"),ifstream(d+"/w.bin",ios::binary),W,H);}
