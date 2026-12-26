#ifdef _WIN32
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#pragma comment(lib,"d3d11.lib")
#pragma comment(lib,"d3dcompiler.lib")
#ifdef _MSC_VER
#pragma comment(lib,"user32.lib")
#pragma comment(lib,"gdi32.lib")
#endif
#endif
#include <iostream>
#include <memory>
#include <chrono>
#include <thread>
#include <algorithm>
#include <fstream>
#include <vector>
#include <filesystem>
#include <cstdint>
#include <stdexcept>
#include <iomanip>
#include <sstream>
using Bytes=std::vector<uint8_t>;
struct GunIO {
 uint16_t latch=0xffff, axes[4]={0,0,0,0}; uint64_t strobes=0;
 bool recoil(unsigned p) const{return !(latch&(1u<<(1-p)));}
 bool lamp(unsigned p) const{return !(latch&(1u<<(3-p)));}
 uint16_t read(unsigned off) const {uint16_t v=axes[off>>2];return (v&3)==3?uint16_t(v+1):v;}
 void write(unsigned off,uint16_t v){if(off==0){latch=v;std::cout<<"GUN outputs P1_CtmRecoil="<<recoil(0)<<" P2_CtmRecoil="<<recoil(1)<<" P1_StartLamp="<<lamp(0)<<" P2_StartLamp="<<lamp(1)<<"\n";}else ++strobes;}
};
static bool gunTest(){GunIO g;g.write(0,0x1d);if(!g.recoil(0)||g.recoil(1)||g.lamp(0)||g.lamp(1))return false;g.write(0,0x16);if(g.recoil(0)||!g.recoil(1)||!g.lamp(0)||g.lamp(1))return false;g.write(2,0);g.axes[2]=0x123;return g.strobes==1&&g.read(8)==0x124&&g.read(10)==0x124;}
struct MDEC {
 uint32_t control=0,command=0,remaining=0,pos=0;
 uint8_t quant[128]={},scale[128]={};
 void writeControl(uint32_t v){if(v&0x80000000u){command=remaining=pos=0;}control=v&0x60000000u;}
 uint32_t status() const {return 0x80040000u|(remaining?0x20000000u:0)|((remaining-1)&0xffffu)|((control&0x40000000u)?0x10000000u:0);}
 bool input(uint32_t v){if(!remaining){unsigned op=v>>29;if(op!=2&&op!=3)return false;command=op;pos=0;remaining=op==2?((v&1)?32:16):32;return true;}auto* dst=command==2?quant:scale;for(unsigned i=0;i<4;i++)dst[pos++]=uint8_t(v>>(8*i));--remaining;return true;}
};
static uint32_t dmaWord(const Bytes& b,unsigned o){uint32_t v=0;for(unsigned i=0;i<4;i++)v|=uint32_t(b[o+i])<<(8*i);return v;}
static void dmaPut(Bytes& b,unsigned o,uint32_t v){for(unsigned i=0;i<4;i++)b[o+i]=uint8_t(v>>(8*i));}
static uint32_t dicrRecalc(uint32_t d){d&=0x7fffffffu;if((d&0x8000u)||((d&0x800000u)&&((d>>16)&(d>>24)&127)))d|=0x80000000u;return d;}
static uint32_t dicrWrite(uint32_t old,uint32_t value,uint32_t mask){uint32_t control=0x00ff803fu&mask;return dicrRecalc(((old&0x7f000000u)&~(value&mask))|((old&0x00ff803fu&~control)|(value&control)));}


static void dmaFinish(Bytes& dma,unsigned ch,uint32_t chcr);
static bool dicrTest(){uint32_t d=dicrRecalc(0x84840000u);if(d!=0x84840000u)return false;if(dicrWrite(d,0x04840000u,0xffffffffu)!=0x00840000u)return false;if(dicrWrite(d,0,0xff000000u)!=d)return false;if(dicrWrite(d,0x04000000u,0xff000000u)!=0x00840000u)return false;return dicrWrite(0,0x8000,0xffff)==0x80008000u;}
static bool mdecDma(MDEC& m,const Bytes& ram,Bytes& dma,uint32_t chcr){uint32_t a=dmaWord(dma,0)&0x00ffffffu,bcr=dmaWord(dma,4);uint64_t count=uint64_t(bcr&65535)*(bcr>>16);if(!(chcr&1)||(chcr&2)||((chcr>>9)&3)!=1||!count||count>m.remaining||(a&3)||uint64_t(a)+count*4>ram.size())return false;for(uint64_t i=0;i<count;i++)if(!m.input(dmaWord(ram,a+unsigned(i*4))))return false;dmaPut(dma,0,(a+uint32_t(count*4))&0xffffff);dmaPut(dma,4,bcr&65535);dmaFinish(dma,0,chcr);return true;}
static bool mdecTest(){MDEC m;Bytes ram(128),dma(128);for(unsigned i=0;i<128;i++)ram[i]=uint8_t(i);if(m.status()!=0x8004ffffu||!m.input(0x40000001)||m.remaining!=32)return false;dmaPut(dma,4,0x10020);if(!mdecDma(m,ram,dma,0x01000201)||m.remaining||m.quant[127]!=127||dmaWord(dma,8)!=0x201)return false;if(!m.input(0x60000000)||!mdecDma(m,ram,(dmaPut(dma,0,0),dmaPut(dma,4,0x10020),dma),0x01000201)||m.scale[127]!=127)return false;m.writeControl(0x80000000);return m.status()==0x8004ffffu;}
struct GTE {
 uint32_t data[32]={},ctrl[32]={};
 static uint32_t sx(uint32_t v){return uint32_t(int32_t(int16_t(v)));}
 uint32_t read(unsigned i) const {if(i==15)return data[14];if(i==28||i==29){uint32_t v=0;for(unsigned j=0;j<3;j++){int x=int16_t(data[9+j]);x=x<0?0:x>3967?31:x/128;v|=uint32_t(x)<<(5*j);}return v;}return data[i];}
 void write(unsigned i,uint32_t v){if(i==15){data[12]=data[13];data[13]=data[14];data[14]=v;return;}if(i==28){for(unsigned j=0;j<3;j++)data[9+j]=((v>>(5*j))&31)*128;return;}if(i==29||i==31)return;if(i==30){data[30]=v;uint32_t x=(v&0x80000000u)?~v:v;unsigned n=0;while(n<32&&!(x&0x80000000u)){++n;x<<=1;}data[31]=n;return;}if(i==1||i==3||i==5||(i>=8&&i<=11))v=sx(v);if(i==7||(i>=16&&i<=19))v&=65535;data[i]=v;}
 void control(unsigned i,uint32_t v){if(i==4||i==12||i==20||i==26||i==27||i==29||i==30)v=sx(v);if(i==31){v&=0x7ffff000u;if(v&0x7f87e000u)v|=0x80000000u;}ctrl[i]=v;}
 static int64_t shift(int64_t v,unsigned n){return v>=0?v>>n:-(((-v)+(int64_t(1)<<n)-1)>>n);}
 int64_t mac44(int64_t v,unsigned i){if(v>((int64_t(1)<<43)-1))ctrl[31]|=1u<<(31-i);if(v<-(int64_t(1)<<43))ctrl[31]|=1u<<(28-i);uint64_t u=uint64_t(v)&((uint64_t(1)<<44)-1);return (u&(uint64_t(1)<<43))?int64_t(u)- (int64_t(1)<<44):int64_t(u);}
 int32_t clamp(int64_t v,int32_t lo,int32_t hi,unsigned flag){if(v<lo||v>hi)ctrl[31]|=1u<<flag;return int32_t(v<lo?lo:v>hi?hi:v);}
 int64_t transform(unsigned row,unsigned mx,unsigned vs,unsigned cv,unsigned sf,bool lm){
 int32_t v[3];if(vs==3){for(unsigned j=0;j<3;j++)v[j]=int16_t(data[9+j]);}else{v[0]=int16_t(data[vs*2]);v[1]=int16_t(data[vs*2]>>16);v[2]=int16_t(data[vs*2+1]);}
 unsigned base=mx*8;int64_t a=cv==3?0:int64_t(int32_t(ctrl[5+cv*8+row]))*4096;
 for(unsigned j=0;j<3;j++){unsigned k=row*3+j;int16_t m=int16_t(ctrl[base+k/2]>>((k&1)*16));a=mac44(a+int64_t(m)*v[j],row+1);}
 int64_t q=shift(a,sf);data[25+row]=uint32_t(q);data[9+row]=uint32_t(clamp(int32_t(q),lm?0:-32768,32767,24-row));return a;
 }
 void mac0(int64_t v){if(v>2147483647LL)ctrl[31]|=1u<<16;if(v< -2147483648LL)ctrl[31]|=1u<<15;data[24]=uint32_t(v);}
 void project(unsigned vs,unsigned sf,bool lm,bool last){
 int64_t z=0;for(unsigned i=0;i<3;i++){auto a=transform(i,0,vs,0,sf,lm);if(i==2)z=a;}
 data[16]=data[17];data[17]=data[18];data[18]=data[19];data[19]=clamp(shift(z,12),0,65535,18);
 unsigned h=ctrl[26]&65535,sz=data[19],q;if(!sz||h>=2*sz){q=0x1ffff;ctrl[31]|=1u<<17;}else q=unsigned((uint64_t(h)*65536+sz/2)/sz);
 int64_t x=int64_t(int32_t(ctrl[24]))+int64_t(int16_t(data[9]))*q,y=int64_t(int32_t(ctrl[25]))+int64_t(int16_t(data[10]))*q;mac0(x);mac0(y);
 int32_t sx=clamp(shift(x,16),-1024,1023,14),sy=clamp(shift(y,16),-1024,1023,13);write(15,uint16_t(sx)|(uint32_t(uint16_t(sy))<<16));
 if(last){int64_t a=int64_t(int32_t(ctrl[28]))+int64_t(int16_t(ctrl[27]))*q;mac0(a);data[8]=clamp(shift(a,12),0,4096,12);}
 }
 void result(unsigned i,int64_t a,unsigned sf,bool lm){int64_t q=shift(mac44(a,i+1),sf);data[25+i]=uint32_t(q);data[9+i]=uint32_t(clamp(int32_t(q),lm?0:-32768,32767,24-i));}
 void rgbPush(){data[20]=data[21];data[21]=data[22];uint32_t v=data[6]&0xff000000u;for(unsigned i=0;i<3;i++)v|=uint32_t(clamp(shift(int32_t(data[25+i]),4),0,255,21-i))<<(8*i);data[22]=v;}
 void interpolate(const int64_t* base,unsigned sf,bool lm){int32_t ir0=int16_t(data[8]);for(unsigned i=0;i<3;i++){int64_t diff=shift(mac44(int64_t(int32_t(ctrl[21+i]))*4096-base[i],i+1),sf);int32_t d=clamp(int32_t(diff),-32768,32767,24-i);result(i,base[i]+int64_t(ir0)*d,sf,lm);}rgbPush();}
 void colorMatrix(unsigned sf,bool lm){uint32_t saved[3]={data[9],data[10],data[11]},out[3];for(unsigned i=0;i<3;i++){for(unsigned j=0;j<3;j++)data[9+j]=saved[j];transform(i,2,3,1,sf,lm);out[i]=data[9+i];}for(unsigned i=0;i<3;i++)data[9+i]=out[i];}
 void modulate(unsigned sf,bool lm,bool depth){int64_t base[3];for(unsigned i=0;i<3;i++)base[i]=int64_t((data[6]>>(8*i))&255)*int16_t(data[9+i])*16;if(depth)interpolate(base,sf,lm);else{for(unsigned i=0;i<3;i++)result(i,base[i],sf,lm);rgbPush();}}
 void lighting(unsigned v,unsigned sf,bool lm,bool color,bool depth=false){for(unsigned i=0;i<3;i++)transform(i,1,v,3,sf,lm);colorMatrix(sf,lm);if(color)modulate(sf,lm,depth);else rgbPush();}
 bool command(uint32_t w){unsigned op=w&63,sf=(w&(1u<<19))?12:0,mx=(w>>17)&3,vs=(w>>15)&3,cv=(w>>13)&3;bool lm=w&1024;
 if(op==0x12&&(mx==3||cv==2))return false;
 if(op!=0x12&&op!=1&&op!=0x30&&op!=6&&op!=0x2d&&op!=0x2e&&op!=0x28&&op!=0x0c&&op!=0x3d&&op!=0x3e&&op!=0x10&&op!=0x11&&op!=0x1e&&op!=0x20&&op!=0x1b&&op!=0x3f&&op!=0x1c&&op!=0x14&&op!=0x29&&op!=0x2a&&op!=0x13&&op!=0x16)return false;
 ctrl[31]=0;
 if(op==0x12){uint32_t saved[3]={data[9],data[10],data[11]},out[3];for(unsigned i=0;i<3;i++){if(vs==3)for(unsigned j=0;j<3;j++)data[9+j]=saved[j];transform(i,mx,vs,cv,sf,lm);out[i]=data[9+i];}for(unsigned i=0;i<3;i++)data[9+i]=out[i];}
 else if(op==1||op==0x30){unsigned n=op==1?1:3;for(unsigned i=0;i<n;i++)project(i,sf,lm,i+1==n);}
 else if(op==0x28||op==0x0c||op==0x3d||op==0x3e){int64_t ir[3]={int16_t(data[9]),int16_t(data[10]),int16_t(data[11])};int64_t d[3]={int16_t(ctrl[0]),int16_t(ctrl[2]),int16_t(ctrl[4])};for(unsigned i=0;i<3;i++){unsigned j=(i+1)%3,k=(i+2)%3;int64_t a=op==0x28?ir[i]*ir[i]:op==0x0c?ir[k]*d[j]-ir[j]*d[k]:ir[i]*int16_t(data[8]);if(op==0x3e)a+=int64_t(int32_t(data[25+i]))*(int64_t(1)<<sf);result(i,a,sf,lm);}if(op==0x3d||op==0x3e)rgbPush();}
 else if(op==0x10||op==0x11){int64_t base[3];for(unsigned i=0;i<3;i++)base[i]=op==0x10?int64_t((data[6]>>(8*i))&255)*65536:int64_t(int16_t(data[9+i]))*4096;interpolate(base,sf,lm);}
 else if(op==0x1e||op==0x20||op==0x1b||op==0x3f){unsigned n=(op==0x20||op==0x3f)?3:1;for(unsigned i=0;i<n;i++)lighting(i,sf,lm,op==0x1b||op==0x3f);}
 else if(op==0x14||op==0x1c){colorMatrix(sf,lm);modulate(sf,lm,op==0x14);}
 else if(op==0x29){modulate(sf,lm,true);}
 else if(op==0x2a){for(unsigned j=0;j<3;j++){uint32_t rgb=data[20];int64_t base[3];for(unsigned i=0;i<3;i++)base[i]=int64_t((rgb>>(8*i))&255)*65536;interpolate(base,sf,lm);}}
 else if(op==0x13||op==0x16){unsigned n=op==0x13?1:3;for(unsigned i=0;i<n;i++)lighting(i,sf,lm,true,true);}
 else if(op==6){int64_t x[3],y[3];for(unsigned i=0;i<3;i++){x[i]=int16_t(data[12+i]);y[i]=int16_t(data[12+i]>>16);}mac0(x[0]*(y[1]-y[2])+x[1]*(y[2]-y[0])+x[2]*(y[0]-y[1]));}
 else{unsigned n=op==0x2d?3:4,sum=0;for(unsigned i=20-n;i<20;i++)sum+=data[i]&65535;int64_t a=int64_t(int16_t(ctrl[op==0x2d?29:30]))*sum;mac0(a);data[7]=clamp(shift(a,12),0,65535,18);}
 if(ctrl[31]&0x7f87e000u)ctrl[31]|=0x80000000u;return true;
 }

};
static bool colorTest(){GTE g;g.ctrl[16]=g.ctrl[18]=g.ctrl[20]=4096;g.data[6]=0x12302010;for(unsigned i=0;i<3;i++)g.write(9+i,4096);if(!g.command(0x4b38041c)||g.data[22]!=g.data[6])return false;for(unsigned i=0;i<3;i++){g.write(9+i,4096);g.ctrl[21+i]=int32_t((g.data[6]>>(8*i))&255)*16;}g.write(8,4096);if(!g.command(0x80014)||g.data[22]!=g.data[6])return false;g.write(8,0);g.data[20]=0x00010203;g.data[21]=0x00040506;g.data[22]=0x00070809;if(!g.command(0x8002a)||g.data[20]!=0x12010203||g.data[21]!=0x12040506||g.data[22]!=0x12070809)return false;return true;}
static bool vectorTest(){GTE g;g.write(9,uint32_t(-3));g.write(10,4);g.write(11,5);if(!g.command(0x4aa00428)||g.data[9]!=9||g.data[10]!=16||g.data[11]!=25)return false;g.write(8,4096);if(!g.command(0x8003d)||g.data[9]!=9||g.data[10]!=16||g.data[11]!=25)return false;g.data[6]=0x12302010;for(unsigned i=0;i<3;i++)g.ctrl[21+i]=int32_t((g.data[6]>>(8*i))&255)*16;if(!g.command(0x80010)||g.data[22]!=g.data[6])return false;return true;}
static bool geometryTest(){GTE g;g.ctrl[0]=4096;g.ctrl[2]=4096;g.ctrl[4]=4096;g.data[0]=uint16_t(-20)|(30u<<16);g.data[1]=100;if(!g.command(0x4a486012)||g.data[9]!=uint32_t(-20)||g.data[10]!=30||g.data[11]!=100)return false;g.ctrl[26]=50;if(!g.command(0x80001)||g.data[19]!=100||g.data[14]!=(uint16_t(-10)|(15u<<16)))return false;g.data[12]=0;g.data[13]=10;g.data[14]=10u<<16;if(!g.command(6)||g.data[24]!=100)return false;g.data[17]=g.data[18]=g.data[19]=100;g.ctrl[29]=4096;if(!g.command(0x2d)||g.data[7]!=300)return false;return !g.command(0x02);}
static bool partialStore(Bytes& ram,Bytes& scratch,Bytes& cache,uint32_t va,uint32_t value,bool left,bool isolate){
 uint32_t a=va&0x1ffffffcu,k=va&3,off=a;Bytes* b=&ram;
 if(isolate&&va<0xa0000000u&&a<ram.size()){b=&cache;off=a&4095;}
 else if(a>=0x1f800000u&&a<0x1f800400u){b=&scratch;off=a-0x1f800000u;}
 if(uint64_t(off)+4>b->size())return false;
 if(left){for(unsigned i=0;i<=k;i++)(*b)[off+i]=uint8_t(value>>(8*(3-k+i)));}
 else{for(unsigned i=k;i<4;i++)(*b)[off+i]=uint8_t(value>>(8*(i-k)));}
 return true;
}
static bool partialStoreTest(){for(unsigned k=0;k<4;k++){for(unsigned l=0;l<2;l++){Bytes r(16,0xaa),s(1024,0xaa),c(4096,0xaa);uint32_t v=0x44332211; if(!partialStore(r,s,c,0x1f8003fc+k,v,l!=0,false))return false;for(unsigned i=0;i<4;i++){unsigned expected=l?(i<=k?0x11+0x11*(3-k+i):0xaa):(i>=k?0x11+0x11*(i-k):0xaa);if(s[1020+i]!=expected)return false;}if(r[0]!=0xaa||!partialStore(r,s,c,0x80000000+k,v,l!=0,true)||r[0]!=0xaa)return false;}}Bytes r(16),s(1024),c(4096);return !partialStore(r,s,c,0x1f800400,0,true,false)&&!partialStore(r,s,c,16,0,false,false);}
static bool gteStore(Bytes& ram,Bytes& scratch,uint32_t addr,uint32_t v){uint32_t a=addr&0x1fffffff; if(a&3)return false;Bytes* b=&ram;uint32_t off=a;if(a>=0x1f800000&&a<0x1f800400){b=&scratch;off=a-0x1f800000;}if(uint64_t(off)+4>b->size())return false;for(unsigned i=0;i<4;i++)(*b)[off+i]=uint8_t(v>>(8*i));return true;}
static bool gteTest(){GTE g;g.control(29,0x155);g.write(1,0xffff);g.write(15,123);g.write(15,456);g.write(28,0x7fff);g.write(30,0xffffffff);return g.ctrl[29]==0x155&&g.read(1)==0xffffffff&&g.read(13)==123&&g.read(15)==456&&g.read(29)==0x7fff&&g.read(31)==32;}
static uint32_t enterException(uint32_t* c,uint32_t p,bool delay,unsigned code){c[14]=delay?p-4:p;c[13]=(c[13]&~0x8000007cu)|(delay?0x80000000u:0)|(code<<2);c[12]=(c[12]&~63u)|((c[12]<<2)&63u);return (c[12]&0x00400000u)?0xbfc00180u:0x80000080u;}
static bool irqPending(uint32_t* c,uint32_t status,uint32_t mask){c[13]=(c[13]&~0x400u)|((status&mask)?0x400u:0);return (c[12]&1u)&&(c[12]&c[13]&0xff00u);}
struct VirtualClock{uint64_t next=564480,frames=0;void tick(uint64_t step,uint32_t& status){if(step>=next){next+=564480;++frames;status|=1;}}};
static bool irqTest(){uint32_t c[32]={},s=0;VirtualClock clock;clock.tick(564479,s);if(s)return false;clock.tick(564480,s);if(s!=1||clock.frames!=1||irqPending(c,s,1))return false;c[12]=0x401;if(!irqPending(c,s,1)||enterException(c,0x1000,false,0)!=0x80000080u||c[14]!=0x1000||irqPending(c,s,1))return false;c[12]=0x401;return !irqPending(c,s,0)&&!(c[13]&0x400);}
static bool exceptionTest(){uint32_t c[32]={};c[12]=0x00400003;c[13]=0x400;if(enterException(c,0x1004,true,8)!=0xbfc00180u||c[14]!=0x1000||c[13]!=0x80000420u||c[12]!=0x0040000cu)return false;c[12]=3;return enterException(c,0x2000,false,8)==0x80000080u&&c[14]==0x2000&&c[13]==0x420&&c[12]==12;}
static uint32_t sharedRead(const Bytes& b,unsigned o,unsigned n){if((n!=1&&n!=2&&n!=4)||(o&(n-1))||o+n>0x4000)throw std::runtime_error("invalid shared read");uint32_t v=0;for(unsigned i=0;i<n;i++)v|=uint32_t(b[o+i])<<(8*i);return v;}
static void sharedWrite(Bytes& b,unsigned o,unsigned n,uint32_t v){if((n!=1&&n!=2&&n!=4)||(o&(n-1))||o+n>0x4000)throw std::runtime_error("invalid shared write");for(unsigned i=0;i<n;i++)b[o+i]=uint8_t(v>>(8*i));}
struct McuProbe {
 unsigned phase=0,polls=0;uint32_t last=0;
 int tick(Bytes& b,uint32_t pc,const uint32_t* r,bool enabled){
 if(pc!=0x8031c5b4u&&pc!=0x8031c480u)return 0;
 if(last!=pc){last=pc;polls=0;}if(++polls!=1024)return polls>=2048?-1:0;
 if(pc==0x8031c5b4u){auto v=sharedRead(b,0x3002,2);std::cout<<"MCU boot poll "<<std::hex<<v<<" expected "<<r[8]<<"\n";if(!enabled||phase!=0||r[7]!=0x1f083002||r[8]!=0x7601||v!=0x3163)return -1;sharedWrite(b,0x3002,2,0x7601);phase=1;}
 else {auto a=sharedRead(b,0x30f0,2),d=sharedRead(b,0x306a,2);std::cout<<"MCU idle poll "<<std::hex<<a<<" "<<d<<"\n";if(!enabled||phase!=1||r[6]!=0x1f0830f0||r[5]!=0x1f08306a||a!=0x3163||d!=0x3163)return -1;sharedWrite(b,0x30f0,2,0);sharedWrite(b,0x306a,2,0);phase=2;}
 std::cout<<"EXPERIMENTAL MCU phase "<<phase<<" (not verified H8 protocol)\n";return 1;
 }
};
static bool mcuTest(){Bytes b(0x10000);uint32_t r[32]={};r[7]=0x1f083002;r[8]=0x7601;r[6]=0x1f0830f0;r[5]=0x1f08306a;sharedWrite(b,0x3002,2,0x3163);sharedWrite(b,0x30f0,2,0x3163);sharedWrite(b,0x306a,2,0x3163);McuProbe m;for(int i=0;i<1023;i++)if(m.tick(b,0x8031c5b4,r,true))return false;if(m.tick(b,0x8031c5b4,r,true)!=1||sharedRead(b,0x3002,2)!=0x7601)return false;for(int i=0;i<1023;i++)if(m.tick(b,0x8031c480,r,true))return false;return m.tick(b,0x8031c480,r,true)==1&&m.phase==2&&sharedRead(b,0x30f0,2)==0&&sharedRead(b,0x306a,2)==0;}
static bool sharedTest(){Bytes b(0x10000);sharedWrite(b,0,4,0x12345678);if(sharedRead(b,0,2)!=0x5678||sharedRead(b,2,2)!=0x1234)return false;sharedWrite(b,3,1,0xab);if(sharedRead(b,0,4)!=0xab345678)return false;sharedWrite(b,2,2,0xffff);if(sharedRead(b,2,2)!=0xffff)return false;sharedWrite(b,2,2,0x10000);return sharedRead(b,2,2)==0&&sharedRead(b,0,2)==0x5678;}
Bytes load(const std::filesystem::path& p){std::ifstream f(p,std::ios::binary);if(!f)throw std::runtime_error("Missing "+p.string());return Bytes(std::istreambuf_iterator<char>(f),{});}
uint32_t crc(const Bytes& b){uint32_t c=~0u;for(auto v:b){c^=v;for(int i=0;i<8;i++)c=(c>>1)^((c&1)?0xedb88320u:0);}return ~c;}
Bytes merge(const Bytes&a,const Bytes&b){if(a.size()!=b.size())throw std::runtime_error("Unequal ROM sizes");Bytes out(a.size()*2);for(size_t i=0;i<a.size();i++){out[2*i]=a[i];out[2*i+1]=b[i];}return out;}
uint32_t word(const Bytes& b,size_t i){return uint32_t(b.at(i))|(uint32_t(b.at(i+1))<<8)|(uint32_t(b.at(i+2))<<16)|(uint32_t(b.at(i+3))<<24);}
static bool gteMemoryTest(){Bytes ram(16),scratch(1024);GTE g;g.write(12,0x12345678);if(!gteStore(ram,scratch,0x1f800100,g.read(12))||word(scratch,0x100)!=0x12345678)return false;g.write(13,word(scratch,0x100));return g.read(13)==0x12345678&&gteStore(ram,scratch,0x8000000c,0xaabbccdd)&&word(ram,12)==0xaabbccdd&&gteStore(ram,scratch,0x9f8003fc,0xdeadbeef)&&word(scratch,1020)==0xdeadbeef&&!gteStore(ram,scratch,0x1f800400,0)&&!gteStore(ram,scratch,0x1f800101,0)&&!gteStore(ram,scratch,16,0);}


static bool hardwareRenderer=false;
#ifdef _WIN32
class HardwareRaster {
 using Dummy=int;
 Microsoft::WRL::ComPtr<ID3D11Device> dev;
 Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx;
 Microsoft::WRL::ComPtr<ID3D11ComputeShader> shader;
 Microsoft::WRL::ComPtr<ID3D11Buffer> buffer,staging,params;
 Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> uav;
 static void check(HRESULT h){if(FAILED(h))throw std::runtime_error("D3D11 raster HRESULT="+std::to_string(uint32_t(h)));}
public:
 HardwareRaster(){
 D3D_FEATURE_LEVEL level,req[]={D3D_FEATURE_LEVEL_11_0};check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,req,1,D3D11_SDK_VERSION,&dev,&level,&ctx));
 const char src[]=R"(
 RWStructuredBuffer<uint> dst:register(u0);
 cbuffer P:register(b0){int4 A,B,C;int4 RGB;int4 bounds;uint4 state;int4 UV;int4 UV2;}
 uint getPixel(uint x,uint y){return dst[(y&511)*1024+(x&1023)];}
 int edge(int2 a,int2 b,int2 p){return (b.x-a.x)*(p.y-a.y)-(b.y-a.y)*(p.x-a.x);}
 [numthreads(8,8,1)] void main(uint3 id:SV_DispatchThreadID){
 int2 p=int2(id.xy)+bounds.xy;if(any(p>bounds.zw))return;
 int u=edge(B.xy,C.xy,p),v=edge(C.xy,A.xy,p),z=edge(A.xy,B.xy,p),area=edge(A.xy,B.xy,C.xy);
 if(u<0||v<0||z<0)return;
 int3 rgb=(u*int3(A.zw,RGB.x)+v*int3(B.zw,RGB.y)+z*int3(C.zw,RGB.z))/area;
 uint t=0;bool textured=(state.y&4)!=0;
 if(textured){uint tx=(u*UV.x+v*UV.z+z*UV2.x)/area,ty=(u*UV.y+v*UV.w+z*UV2.y)/area;uint tw=UV2.z,mx=(tw&31)*8,my=((tw>>5)&31)*8;tx=((tx&~mx)|(((tw>>10)&31)*8&mx))&255;ty=((ty&~my)|(((tw>>15)&31)*8&my))&255;uint page=state.z,clut=state.w,bx=(page&15)*64,by=((page>>4)&1)*256,depth=(page>>7)&3;if(depth>=2)t=getPixel(bx+tx,by+ty);else{uint index=depth==0?(getPixel(bx+tx/4,by+ty)>>((tx&3)*4))&15:(getPixel(bx+tx/2,by+ty)>>((tx&1)*8))&255;t=getPixel((clut&63)*16+index,(clut>>6)&511);}if(!t)return;int3 tex=int3(t&31,(t>>5)&31,(t>>10)&31);rgb=(state.y&1)?tex:min(int3(31,31,31),tex*rgb/128);}else rgb>>=3;
 uint addr=p.y*1024+p.x,old=dst[addr];if((state.x&4096)&&(old&32768))return;
 if((state.y&2)&&(!textured||(t&32768))){int3 a=int3(old&31,(old>>5)&31,(old>>10)&31);uint m=(state.z>>5)&3;rgb=clamp(m==0?(a>>1)+(rgb>>1):m==1?a+rgb:m==2?a-rgb:a+(rgb>>2),0,31);}
 dst[addr]=uint(rgb.x|(rgb.y<<5)|(rgb.z<<10))|(t&32768)|((state.x&2048)?32768:0);
 })";
 Microsoft::WRL::ComPtr<ID3DBlob> code,err;HRESULT hr=D3DCompile(src,sizeof(src)-1,nullptr,nullptr,nullptr,"main","cs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&err);if(FAILED(hr)&&err)std::cerr<<static_cast<const char*>(err->GetBufferPointer())<<"\n";check(hr);check(dev->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&shader));
 D3D11_BUFFER_DESC d{};d.ByteWidth=1024*512*4;d.Usage=D3D11_USAGE_DEFAULT;d.BindFlags=D3D11_BIND_UNORDERED_ACCESS;d.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;d.StructureByteStride=4;check(dev->CreateBuffer(&d,nullptr,&buffer));
 D3D11_UNORDERED_ACCESS_VIEW_DESC u{};u.Format=DXGI_FORMAT_UNKNOWN;u.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;u.Buffer.NumElements=1024*512;check(dev->CreateUnorderedAccessView(buffer.Get(),&u,&uav));
 d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.MiscFlags=0;d.StructureByteStride=0;check(dev->CreateBuffer(&d,nullptr,&staging));d={};d.ByteWidth=128;d.Usage=D3D11_USAGE_DEFAULT;d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;check(dev->CreateBuffer(&d,nullptr,&params));
 }
 bool pending=false;uint64_t dispatches=0,flushes=0,syncNs=0,uploadNs=0;
 void draw(std::vector<uint16_t>& v,const int* p,unsigned w,unsigned h){if(!pending){auto begin=std::chrono::steady_clock::now();std::vector<uint32_t> data(v.begin(),v.end());ctx->UpdateSubresource(buffer.Get(),0,nullptr,data.data(),0,0);pending=true;uploadNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-begin).count();}ctx->UpdateSubresource(params.Get(),0,nullptr,p,0,0);ctx->CSSetShader(shader.Get(),nullptr,0);ID3D11Buffer* cb[]={params.Get()};ctx->CSSetConstantBuffers(0,1,cb);ID3D11UnorderedAccessView* u[]={uav.Get()};ctx->CSSetUnorderedAccessViews(0,1,u,nullptr);ctx->Dispatch((w+7)/8,(h+7)/8,1);u[0]=nullptr;ctx->CSSetUnorderedAccessViews(0,1,u,nullptr);++dispatches;}
 void sync(std::vector<uint16_t>& v){if(!pending)return;auto begin=std::chrono::steady_clock::now();ctx->CopyResource(staging.Get(),buffer.Get());D3D11_MAPPED_SUBRESOURCE m{};check(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&m));auto p=static_cast<const uint32_t*>(m.pData);for(size_t i=0;i<v.size();i++)v[i]=uint16_t(p[i]);ctx->Unmap(staging.Get(),0);pending=false;++flushes;syncNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-begin).count();}
};
#endif
struct GPU {
 std::vector<uint16_t> vram=std::vector<uint16_t>(1024*512);
 uint32_t status=0x14802000, mode=0, origin=0, horizontal=0, vertical=0, readback=0, textureWindow=0;
 std::vector<uint32_t> packet; unsigned needed=0,x=0,y=0,w=0,h=0,pos=0,total=0; bool dirty=false; uint64_t pixels=0,polygons=0;
 uint64_t videoStep=0, rasterNs=0;
#ifdef _WIN32
 std::unique_ptr<HardwareRaster> hw;
#endif
 void sync(){
#ifdef _WIN32
 if(hw)hw->sync(vram);
#endif
 }
 void enableHardware(){
#ifdef _WIN32
 hw=std::make_unique<HardwareRaster>();std::cout<<"D3D11 hybrid renderer enabled (textured and untextured triangles, overlap fallback)\n";
#else
 throw std::runtime_error("D3D11 requires Windows");
#endif
 }

 unsigned scanline() const {return unsigned((videoStep%564480)*263/564480);}
 bool vblank() const {unsigned l=scanline(),start=vertical&1023,end=(vertical>>10)&1023;return end>start?(l<start||l>=end):l>=240;}
 bool hblank() const {return ((videoStep%564480)*263%564480)>=451584;}
 uint32_t stat() const {unsigned dir=(status>>29)&3;bool interlace=(mode&0x20)!=0,high=(mode&0x24)==0x24;unsigned field=unsigned(videoStep/564480)&1;unsigned parity=high?field:scanline()&1;return (status&~0x8e002000u)|0x14000000u|((dir==1||dir==2)?0x02000000u:0)|((!interlace||field)?0x2000u:0)|((!vblank()&&parity)?0x80000000u:0);}

 void pixel(unsigned xx,unsigned yy,uint16_t v){vram[(yy&511)*1024+(xx&1023)]=v;dirty=true;++pixels;}
 void gp1(uint32_t v){
 unsigned op=v>>24;static uint64_t commands=0;if(++commands<=256||commands%4096==0)std::cout<<"GP1 "<<std::hex<<v<<"\n";
 switch(op){
 case 0:status=0x14802000;mode=origin=horizontal=vertical=readback=textureWindow=0;left=top=right=bottom=ox=oy=0;packet.clear();needed=total=pos=0;break;
 case 1:packet.clear();needed=total=pos=0;break;
 case 2:status&=~(1u<<24);break;
 case 3:status=(status&~(1u<<23))|((v&1)<<23);break;
 case 4:status=(status&~(3u<<29))|((v&3)<<29);break;
 case 5:origin=v&0x7ffff;break;
 case 6:horizontal=v&0xffffff;break;
 case 7:vertical=v&0xfffff;break;
 case 8:mode=v&255;status=(status&~0x007f0000u)|((v&0x3f)<<17)|((v&0x40)<<10);break;
 case 9:break; // board-specific initial configuration, no modeled effect
 case 0x10:{switch(v&15){case 2:readback=textureWindow;break;case 3:readback=uint32_t(left)|(uint32_t(top)<<10);break;case 4:readback=uint32_t(right)|(uint32_t(bottom)<<10);break;case 5:readback=(uint32_t(ox)&2047)|((uint32_t(oy)&2047)<<11);break;case 7:readback=2;break;case 8:readback=0;break;default:break;}std::cout<<"GPU info "<<std::hex<<(v&15)<<" -> "<<readback<<"\n";break;}
 default:throw std::runtime_error("unsupported GP1 command "+std::to_string(op));
 }}

 int left=0,top=0,right=1023,bottom=511,ox=0,oy=0;
 struct Vertex{int x,y,r,g,b,u=0,v=0;};
 static int sign11(unsigned v){return int(v&1023)-int(v&1024);}
 Vertex vertex(uint32_t xy,uint32_t rgb){return {sign11(xy)+ox,sign11(xy>>16)+oy,int(rgb&255),int((rgb>>8)&255),int((rgb>>16)&255)};}
 static int edge(Vertex a,Vertex b,int x,int y){return (b.x-a.x)*(y-a.y)-(b.y-a.y)*(x-a.x);}
 uint16_t texel(unsigned u,unsigned v,unsigned page,unsigned clut) const {
 unsigned mx=(textureWindow&31)*8,my=((textureWindow>>5)&31)*8;
 u=((u&~mx)|(((textureWindow>>10)&31)*8&mx))&255;v=((v&~my)|(((textureWindow>>15)&31)*8&my))&255;
 unsigned bx=(page&15)*64,by=((page>>4)&1)*256,depth=(page>>7)&3;
 auto get=[&](unsigned xx,unsigned yy){return vram[(yy&511)*1024+(xx&1023)];};
 if(depth>=2)return get(bx+u,by+v);
 unsigned index=depth==0?(get(bx+u/4,by+v)>>((u&3)*4))&15:(get(bx+u/2,by+v)>>((u&1)*8))&255;
 return get((clut&63)*16+index,(clut>>6)&511);
 }
 void drawPixel(int xx,int yy,uint16_t color,bool semi,unsigned page){
 if(xx<left||xx>right||yy<top||yy>bottom||xx<0||xx>=1024||yy<0||yy>=512)return;
 uint16_t old=vram[yy*1024+xx];if((status&0x1000)&&(old&0x8000))return;
 if(semi){unsigned out=color&0x8000;for(unsigned s=0;s<15;s+=5){int a=(old>>s)&31,b=(color>>s)&31,k=0;switch((page>>5)&3){case 0:k=(a>>1)+(b>>1);break;case 1:k=a+b;break;case 2:k=a-b;break;case 3:k=a+(b>>2);break;}out|=unsigned(std::max(0,std::min(31,k)))<<s;}color=uint16_t(out);}
 pixel(xx,yy,color|((status&0x800)?0x8000:0));
 }
 void shade(int xx,int yy,int r,int g,int b,unsigned u,unsigned v,unsigned op,unsigned page,unsigned clut){
 bool textured=op&4;uint16_t t=textured?texel(u,v,page,clut):0;if(textured&&!t)return;
 auto ch=[&](int c,unsigned s){return textured?((op&1)?int((t>>s)&31):std::min(31,int((t>>s)&31)*c/128)):c>>3;};
 uint16_t color=uint16_t(ch(r,0)|(ch(g,5)<<5)|(ch(b,10)<<10)|(t&0x8000));
 drawPixel(xx,yy,color,(op&2)&&(!textured||(t&0x8000)),page);
 }
 void triangle(Vertex a,Vertex b,Vertex c,unsigned op=0,unsigned page=0,unsigned clut=0){
 int area=edge(a,b,c.x,c.y);if(!area)return;if(area<0){Vertex t=b;b=c;c=t;area=-area;}
 int xmin=std::max(left,std::min(a.x,std::min(b.x,c.x))),xmax=std::min(right,std::max(a.x,std::max(b.x,c.x)));
 int ymin=std::max(top,std::min(a.y,std::min(b.y,c.y))),ymax=std::min(bottom,std::max(a.y,std::max(b.y,c.y)));
#ifdef _WIN32
 if(hw&&area<=8000000){int x0=std::max(0,xmin),y0=std::max(0,ymin),x1=std::min(1023,xmax),y1=std::min(511,ymax);if(x0>x1||y0>y1)return;
 bool safe=true;if(op&4){unsigned depth=(page>>7)&3,bx=(page&15)*64,by=((page>>4)&1)*256,tw=depth==0?64:depth==1?128:256;auto overlaps=[&](unsigned x,unsigned y,unsigned w,unsigned h){for(unsigned k=0;k<w;k++){unsigned xx=(x+k)&1023;if(int(xx)>=x0&&int(xx)<=x1&&int(y)<=y1&&int(y+h-1)>=y0)return true;}return false;};safe=!overlaps(bx,by,tw,256)&&(depth>=2||!overlaps((clut&63)*16,(clut>>6)&511,depth==0?16:256,1));}if(safe){int p[]={a.x,a.y,a.r,a.g,b.x,b.y,b.r,b.g,c.x,c.y,c.r,c.g,a.b,b.b,c.b,0,x0,y0,x1,y1,int(status),int(op),int(page),int(clut),a.u,a.v,b.u,b.v,c.u,c.v,int(textureWindow),0};hw->draw(vram,p,x1-x0+1,y1-y0+1);dirty=true;return;}}
#endif
 sync();
 int du=b.y-c.y,dv=c.y-a.y,dz=a.y-b.y;
 int ru=edge(b,c,xmin,ymin),rv=edge(c,a,xmin,ymin),rz=edge(a,b,xmin,ymin);
 bool flat=a.r==b.r&&a.r==c.r&&a.g==b.g&&a.g==c.g&&a.b==b.b&&a.b==c.b;
 for(int yy=ymin;yy<=ymax;yy++,ru+=c.x-b.x,rv+=a.x-c.x,rz+=b.x-a.x)
 for(int xx=xmin,u=ru,v=rv,z=rz;xx<=xmax;xx++,u+=du,v+=dv,z+=dz){if(u<0||v<0||z<0)continue;
 auto mix=[&](int p,int q,int r){return int((int64_t(u)*p+int64_t(v)*q+int64_t(z)*r)/area);};
 shade(xx,yy,flat?a.r:mix(a.r,b.r,c.r),flat?a.g:mix(a.g,b.g,c.g),flat?a.b:mix(a.b,b.b,c.b),(op&4)?mix(a.u,b.u,c.u):0,(op&4)?mix(a.v,b.v,c.v):0,op,page,clut);
 }}
 void triangleReference(Vertex a,Vertex b,Vertex c,unsigned op=0,unsigned page=0,unsigned clut=0){
 int area=edge(a,b,c.x,c.y);if(!area)return;if(area<0){Vertex t=b;b=c;c=t;area=-area;}
 int xmin=std::max(left,std::min(a.x,std::min(b.x,c.x))),xmax=std::min(right,std::max(a.x,std::max(b.x,c.x)));
 int ymin=std::max(top,std::min(a.y,std::min(b.y,c.y))),ymax=std::min(bottom,std::max(a.y,std::max(b.y,c.y)));
 for(int yy=ymin;yy<=ymax;yy++)for(int xx=xmin;xx<=xmax;xx++){
 int u=edge(b,c,xx,yy),v=edge(c,a,xx,yy),z=edge(a,b,xx,yy);if(u<0||v<0||z<0)continue;
 auto mix=[&](int p,int q,int r){return int((int64_t(u)*p+int64_t(v)*q+int64_t(z)*r)/area);};
 shade(xx,yy,mix(a.r,b.r,c.r),mix(a.g,b.g,c.g),mix(a.b,b.b,c.b),mix(a.u,b.u,c.u),mix(a.v,b.v,c.v),op,page,clut);
 }}
 void polygon(unsigned op){auto begin=std::chrono::steady_clock::now();++polygons;bool gouraud=op&16,tex=op&4;unsigned count=(op&8)?4:3,k=1,page=status&0x1ff,clut=0;Vertex p[4];uint32_t rgb=packet[0];for(unsigned i=0;i<count;i++){if(i&&gouraud)rgb=packet[k++];p[i]=vertex(packet[k++],rgb);if(tex){uint32_t uv=packet[k++];p[i].u=uv&255;p[i].v=(uv>>8)&255;if(i==0)clut=uv>>16;if(i==1)page=(uv>>16)&0x1ff;}}if(tex)status=(status&~0x1ffu)|page;triangle(p[0],p[1],p[2],op,page,clut);if(count==4)triangle(p[1],p[2],p[3],op,page,clut);rasterNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-begin).count();}
 void line(unsigned op){bool gouraud=op&16;auto a=vertex(packet[1],packet[0]),b=vertex(packet[gouraud?3:2],packet[gouraud?2:0]);int dx=b.x-a.x,dy=b.y-a.y,n=std::max(std::abs(dx),std::abs(dy));if(n==0||std::abs(dx)>=1024||std::abs(dy)>=512)return;for(int i=0;i<n;i++){auto mix=[&](int p,int q){return p+(q-p)*i/n;};shade(mix(a.x,b.x),mix(a.y,b.y),mix(a.r,b.r),mix(a.g,b.g),mix(a.b,b.b),0,0,op,status&0x1ff,0);}}
 void rectangle(unsigned op){bool tex=op&4;auto p=vertex(packet[1],packet[0]);unsigned uv=tex?packet[2]:0,sz=(op>>3)&3,ww=0,hh=0;if(!sz){unsigned wh=packet[tex?3:2];ww=wh&1023;hh=(wh>>16)&511;}else ww=hh=sz==1?1:sz==2?8:16;for(unsigned j=0;j<hh;j++)for(unsigned i=0;i<ww;i++)shade(p.x+int(i),p.y+int(j),p.r,p.g,p.b,(uv&255)+i,((uv>>8)&255)+j,op,status&0x1ff,uv>>16);}
 void copyVram(){unsigned sx=packet[1]&1023,sy=(packet[1]>>16)&511,dx=packet[2]&1023,dy=(packet[2]>>16)&511,ww=((packet[3]-1)&1023)+1,hh=(((packet[3]>>16)-1)&511)+1;std::vector<uint16_t> temp;temp.reserve(ww*hh);for(unsigned j=0;j<hh;j++)for(unsigned i=0;i<ww;i++)temp.push_back(vram[((sy+j)&511)*1024+((sx+i)&1023)]);for(unsigned j=0;j<hh;j++)for(unsigned i=0;i<ww;i++){unsigned xx=(dx+i)&1023,yy=(dy+j)&511;if((status&0x1000)&&(vram[yy*1024+xx]&0x8000))continue;pixel(xx,yy,temp[j*ww+i]|((status&0x800)?0x8000:0));}std::cout<<"VRAM copy "<<std::dec<<ww<<"x"<<hh<<"\n";}

 void gp0(uint32_t v){
 if(total)sync();
 // State-only commands do not access VRAM. Synchronize only before CPU drawing or transfers.
 if(total){for(unsigned i=0;i<2&&pos<total;i++,pos++)pixel(x+pos%w,y+pos/w,uint16_t(v>>(16*i)));if(pos==total){total=0;static uint64_t uploads=0;if(++uploads<=32||uploads%256==0)std::cout<<"GPU upload complete\n";}return;}
 if(packet.empty()){
 unsigned op=v>>24;static uint64_t commands=0;if(++commands<=256||commands%4096==0)std::cout<<"GP0 "<<std::hex<<v<<"\n";
 if(op==0||op==1)return;
 if(op>=0xe1&&op<=0xe6){if(op==0xe1)status=(status&~0x7ffu)|(v&0x7ff);if(op==0xe2)textureWindow=v&0xfffff;if(op==0xe3){left=v&1023;top=(v>>10)&511;}if(op==0xe4){right=v&1023;bottom=(v>>10)&511;}if(op==0xe5){ox=sign11(v);oy=sign11(v>>11);}if(op==0xe6)status=(status&~0x1800u)|((v&3)<<11);return;}
 if(op==2||op==0xa0)needed=3;else if(op>=0x80&&op<=0x9f)needed=4;else if(op>=0x20&&op<=0x3f){unsigned n=(op&8)?4:3;needed=1+n+((op&4)?n:0)+((op&16)?n-1:0);}else if((op>=0x40&&op<=0x47)||(op>=0x50&&op<=0x57))needed=(op&16)?4:3;else if(op>=0x60&&op<=0x7f)needed=2+((op&4)?1:0)+(((op>>3)&3)?0:1);else throw std::runtime_error("unsupported GP0 command "+std::to_string(op));
 }
 packet.push_back(v);if(packet.size()!=needed)return;
 unsigned op=packet[0]>>24;if(op<0x20||op>0x3f)sync();if((op>=0x40&&op<=0x47)||(op>=0x50&&op<=0x57)){line(op);packet.clear();needed=0;return;}if(op>=0x80&&op<=0x9f){copyVram();packet.clear();needed=0;return;}if(op>=0x60&&op<=0x7f){rectangle(op);packet.clear();needed=0;return;}if(op>=0x20&&op<=0x3f){polygon(op);packet.clear();needed=0;return;}x=packet[1]&1023;y=(packet[1]>>16)&511;
 if(op==2){x&=~15u;w=((packet[2]&1023)+15)&~15u;h=(packet[2]>>16)&511;uint32_t rgb=packet[0];uint16_t color=uint16_t(((rgb>>3)&31)|((rgb>>6)&0x3e0)|((rgb>>9)&0x7c00));for(unsigned j=0;j<h;j++)for(unsigned i=0;i<w;i++)pixel(x+i,y+j,color);}
 else{w=((packet[2]-1)&1023)+1;h=(((packet[2]>>16)-1)&511)+1;pos=0;total=w*h;}
 packet.clear();needed=0;
 }
 void displayDump(const std::string& path) const {
 unsigned div=(mode&0x40)?7:((mode&3)==0?10:(mode&3)==1?8:(mode&3)==2?5:4);
 unsigned hs=horizontal&4095,he=(horizontal>>12)&4095,vs=vertical&1023,ve=(vertical>>10)&1023;
 unsigned ww=he>hs?std::min(640u,(he-hs)/div):256u,hh=ve>vs?std::min(512u,(ve-vs)*((mode&0x24)==0x24?2:1)):240u;
 if(!ww||!hh)return;unsigned stride=(ww*3+3)&~3u,bx=origin&1023,by=(origin>>10)&511;
 std::ofstream f(path,std::ios::binary);if(!f)return;
 auto put=[&](uint32_t v,unsigned n){for(unsigned i=0;i<n;i++)f.put(char(v>>(8*i)));};
 f.write("BM",2);put(54+stride*hh,4);put(0,4);put(54,4);put(40,4);put(ww,4);put(hh,4);put(1,2);put(24,2);put(0,4);put(stride*hh,4);for(int i=0;i<4;i++)put(0,4);
 for(unsigned j=hh;j>0;--j){unsigned row=((by+j-1)&511)*1024;for(unsigned i=0;i<ww;i++){if(status&0x800000){put(0,3);continue;}if(mode&16){auto byte=[&](unsigned b){b&=2047;return unsigned(vram[row+b/2]>>((b&1)*8))&255;};unsigned b=bx*2+i*3;f.put(char(byte(b+2)));f.put(char(byte(b+1)));f.put(char(byte(b)));}else{uint16_t p=vram[row+((bx+i)&1023)];for(int s=10;s>=0;s-=5){unsigned a=(p>>s)&31;f.put(char((a<<3)|(a>>2)));}}}for(unsigned k=ww*3;k<stride;k++)f.put(0);}
 std::cout<<"DISPLAY "<<path<<" "<<std::dec<<ww<<"x"<<hh<<" origin="<<bx<<","<<by<<" mode="<<std::hex<<mode<<" disabled="<<bool(status&0x800000)<<"\n";
 }
 void dump() const {
 std::ofstream f("vram-v58.bmp",std::ios::binary);if(!f)return;
 auto put=[&](uint32_t v,unsigned n){for(unsigned i=0;i<n;i++)f.put(char(v>>(8*i)));};
 f.write("BM",2);put(54+1024*512*3,4);put(0,4);put(54,4);put(40,4);put(1024,4);put(512,4);put(1,2);put(24,2);put(0,4);put(1024*512*3,4);for(int i=0;i<4;i++)put(0,4);
 for(int j=511;j>=0;j--)for(unsigned i=0;i<1024;i++){uint16_t p=vram[j*1024+i];for(int s=10;s>=0;s-=5){unsigned a=(p>>s)&31;f.put(char((a<<3)|(a>>2)));}}
 std::cout<<"VRAM export dirty="<<dirty<<" polygons="<<std::dec<<polygons<<" pixel_writes="<<pixels<<"\n";
 }
 bool exportOnExit=true;~GPU(){if(exportOnExit){sync();
#ifdef _WIN32
 if(hw)std::cout<<"D3D11 dispatches="<<std::dec<<hw->dispatches<<" syncs="<<hw->flushes<<" sync_ms="<<hw->syncNs/1000000<<" upload_ms="<<hw->uploadNs/1000000<<"\n";
#endif
 dump();displayDump("display-v58.bmp");}}
};

#ifdef _WIN32
static bool inputTrace=false;
static bool rawDisplay=false;
class LiveWindow {
 HWND hwnd=nullptr; HDC paintDC=nullptr; HBITMAP paintBitmap=nullptr; HGDIOBJ paintOld=nullptr; int paintW=0,paintH=0; uint64_t paintCount=0,latePaints=0; double maxPaintGap=0,sumPaintGap=0; std::chrono::steady_clock::time_point lastActualPaint{}; std::vector<uint32_t> pixels,back; unsigned w=0,h=0; uint64_t disabledFrames=0,blackFrames=0,heldFrames=0,originChanges=0; unsigned lastOrigin=~0u,blankRun=0; bool closed=false,fullscreen=false; WINDOWPLACEMENT saved{sizeof(WINDOWPLACEMENT)}; std::chrono::steady_clock::time_point lastPaint{},lastTitle=std::chrono::steady_clock::now(); uint64_t lastStep=0,lastFrame=0;
 void releasePaint(){if(paintBitmap){SelectObject(paintDC,paintOld);DeleteObject(paintBitmap);paintBitmap=nullptr;}if(paintDC){DeleteDC(paintDC);paintDC=nullptr;}paintW=paintH=0;}
 void toggle(){if(!hwnd)return;if(!fullscreen){GetWindowPlacement(hwnd,&saved);MONITORINFO mi{sizeof(MONITORINFO)};if(!GetMonitorInfoW(MonitorFromWindow(hwnd,MONITOR_DEFAULTTONEAREST),&mi))return;SetWindowLongPtrW(hwnd,GWL_STYLE,WS_POPUP|WS_VISIBLE);SetWindowPos(hwnd,HWND_TOP,mi.rcMonitor.left,mi.rcMonitor.top,mi.rcMonitor.right-mi.rcMonitor.left,mi.rcMonitor.bottom-mi.rcMonitor.top,SWP_FRAMECHANGED);fullscreen=true;}else{SetWindowLongPtrW(hwnd,GWL_STYLE,WS_OVERLAPPEDWINDOW|WS_VISIBLE);SetWindowPlacement(hwnd,&saved);SetWindowPos(hwnd,nullptr,0,0,0,0,SWP_NOMOVE|SWP_NOSIZE|SWP_NOZORDER|SWP_FRAMECHANGED);fullscreen=false;}}
 static LRESULT CALLBACK proc(HWND win,UINT msg,WPARAM wp,LPARAM lp){
  if(msg==WM_NCCREATE){auto cs=reinterpret_cast<CREATESTRUCTW*>(lp);SetWindowLongPtrW(win,GWLP_USERDATA,reinterpret_cast<LONG_PTR>(cs->lpCreateParams));}
  auto self=reinterpret_cast<LiveWindow*>(GetWindowLongPtrW(win,GWLP_USERDATA));
  if(self){if((msg==WM_KEYDOWN||msg==WM_KEYUP)&&inputTrace&&(wp=='1'||wp=='2'||wp=='5'||wp=='6')){if(msg==WM_KEYUP||!(lp&(1LL<<30)))std::cout<<"INPUT "<<(wp=='1'?"START1":wp=='2'?"START2":wp=='5'?"COIN1":"COIN2")<<" "<<(msg==WM_KEYDOWN?"down":"up")<<"\n";return 0;}if(msg==WM_KEYDOWN&&wp==VK_F11){if(!(lp&(1LL<<30)))self->toggle();return 0;}if(msg==WM_CLOSE||(msg==WM_KEYDOWN&&wp==VK_ESCAPE)){self->closed=true;DestroyWindow(win);return 0;}
   if(msg==WM_DESTROY){self->hwnd=nullptr;self->closed=true;return 0;}
   if(msg==WM_ERASEBKGND)return 1;
   if(msg==WM_PAINT){PAINTSTRUCT ps;HDC dc=BeginPaint(win,&ps);RECT rc;GetClientRect(win,&rc);HDC screen=dc;if(self->paintW!=rc.right||self->paintH!=rc.bottom||!self->paintBitmap){self->releasePaint();if(rc.right>0&&rc.bottom>0){self->paintDC=CreateCompatibleDC(screen);if(self->paintDC)self->paintBitmap=CreateCompatibleBitmap(screen,rc.right,rc.bottom);if(self->paintBitmap){self->paintOld=SelectObject(self->paintDC,self->paintBitmap);self->paintW=rc.right;self->paintH=rc.bottom;}}}if(self->paintBitmap)dc=self->paintDC;FillRect(dc,&rc,static_cast<HBRUSH>(GetStockObject(BLACK_BRUSH)));
    if(self->w&&self->h){int cw=rc.right,ch=rc.bottom,dw=cw,dh=cw*3/4;if(dh>ch){dh=ch;dw=ch*4/3;}BITMAPINFO bi{};bi.bmiHeader.biSize=sizeof(BITMAPINFOHEADER);bi.bmiHeader.biWidth=self->w;bi.bmiHeader.biHeight=-int(self->h);bi.bmiHeader.biPlanes=1;bi.bmiHeader.biBitCount=32;bi.bmiHeader.biCompression=BI_RGB;SetStretchBltMode(dc,COLORONCOLOR);StretchDIBits(dc,(cw-dw)/2,(ch-dh)/2,dw,dh,0,0,self->w,self->h,self->pixels.data(),&bi,DIB_RGB_COLORS,SRCCOPY);}
    if(self->paintBitmap)BitBlt(screen,0,0,rc.right,rc.bottom,self->paintDC,0,0,SRCCOPY);auto now=std::chrono::steady_clock::now();if(self->lastActualPaint.time_since_epoch().count()){double ms=std::chrono::duration<double,std::milli>(now-self->lastActualPaint).count();self->sumPaintGap+=ms;self->maxPaintGap=std::max(self->maxPaintGap,ms);if(ms>20.0)++self->latePaints;}self->lastActualPaint=now;++self->paintCount;EndPaint(win,&ps);return 0;}}
  return DefWindowProcW(win,msg,wp,lp);
 }
public:
 explicit LiveWindow(bool enabled){if(!enabled)return;WNDCLASSW wc{};wc.lpfnWndProc=proc;wc.hInstance=GetModuleHandleW(nullptr);wc.lpszClassName=L"System12Live";wc.hCursor=LoadCursorW(nullptr,MAKEINTRESOURCEW(32512));RegisterClassW(&wc);RECT rc{0,0,800,600};AdjustWindowRect(&rc,WS_OVERLAPPEDWINDOW,FALSE);hwnd=CreateWindowExW(0,wc.lpszClassName,L"Ghoul Panic - System12Recomp V0.59",WS_OVERLAPPEDWINDOW|WS_VISIBLE,CW_USEDEFAULT,CW_USEDEFAULT,rc.right-rc.left,rc.bottom-rc.top,nullptr,nullptr,wc.hInstance,this);if(!hwnd)throw std::runtime_error("Cannot create Windows display");}
 ~LiveWindow(){releasePaint();std::cout<<"PAINT count="<<std::dec<<paintCount<<" mean_gap_ms="<<(paintCount>1?sumPaintGap/(paintCount-1):0)<<" max_gap_ms="<<maxPaintGap<<" gaps_over_20ms="<<latePaints<<"\n";std::cout<<"DISPLAY diagnostics disabled="<<std::dec<<disabledFrames<<" black="<<blackFrames<<" held="<<heldFrames<<" origin_changes="<<originChanges<<"\n";if(hwnd)DestroyWindow(hwnd);}
 bool pump(){MSG msg;while(PeekMessageW(&msg,nullptr,0,0,PM_REMOVE)){TranslateMessage(&msg);DispatchMessageW(&msg);}return !closed;}
 void present(GPU& g,bool paced){if(!hwnd)return;auto now=std::chrono::steady_clock::now();double elapsed=std::chrono::duration<double>(now-lastTitle).count();if(elapsed>=1){auto frame=g.videoStep/564480;std::wstring title=L"Ghoul Panic - "+std::to_wstring(unsigned((frame-lastFrame)/elapsed))+L" virtual FPS | "+std::to_wstring((g.videoStep-lastStep)/elapsed/1e6).substr(0,5)+L" MIPS";SetWindowTextW(hwnd,title.c_str());lastTitle=now;lastStep=g.videoStep;lastFrame=frame;}if(!paced&&now-lastPaint<std::chrono::milliseconds(16))return;lastPaint=now;g.sync();unsigned div=(g.mode&0x40)?7:((g.mode&3)==0?10:(g.mode&3)==1?8:(g.mode&3)==2?5:4);unsigned hs=g.horizontal&4095,he=(g.horizontal>>12)&4095,vs=g.vertical&1023,ve=(g.vertical>>10)&1023;unsigned nw=he>hs?std::min(640u,(he-hs)/div):256u,nh=ve>vs?std::min(512u,(ve-vs)*((g.mode&0x24)==0x24?2:1)):240u;back.resize(nw*nh);bool disabled=(g.status&0x800000)!=0;unsigned nonblack=0;if(g.origin!=lastOrigin){++originChanges;lastOrigin=g.origin;}unsigned bx=g.origin&1023,by=(g.origin>>10)&511;
 for(unsigned y=0;y<nh;y++){unsigned row=((by+y)&511)*1024;for(unsigned x=0;x<nw;x++){uint32_t rgb=0;if(!(g.status&0x800000)){if(g.mode&16){auto byte=[&](unsigned b){b&=2047;return unsigned(g.vram[row+b/2]>>((b&1)*8))&255;};unsigned b=bx*2+x*3;rgb=(byte(b)<<16)|(byte(b+1)<<8)|byte(b+2);}else{uint16_t p=g.vram[row+((bx+x)&1023)];auto expand=[](unsigned a){return (a<<3)|(a>>2);};rgb=(expand(p&31)<<16)|(expand((p>>5)&31)<<8)|expand((p>>10)&31);}}back[y*nw+x]=rgb;if(rgb)++nonblack;}}
 if(disabled)++disabledFrames;if(!nonblack)++blackFrames;if(disabled||!nonblack){++blankRun;if(blankRun==1&&blackFrames<=32)std::cout<<"DISPLAY blank step="<<std::dec<<g.videoStep<<" disabled="<<disabled<<" origin="<<std::hex<<g.origin<<" mode="<<g.mode<<"\n";if(!rawDisplay&&!pixels.empty()&&blankRun<=2){++heldFrames;return;}}else blankRun=0;w=nw;h=nh;pixels.swap(back);
 InvalidateRect(hwnd,nullptr,FALSE);if(paced)UpdateWindow(hwnd);}
};
#else
static bool inputTrace=false;
static bool rawDisplay=false;
class LiveWindow {public:explicit LiveWindow(bool enabled){if(enabled)throw std::runtime_error("Live window requires Windows");}bool pump(){return true;}void present(GPU&,bool){}};
#endif


static void dmaFinish(Bytes& dma,unsigned ch,uint32_t chcr){dmaPut(dma,ch*16+8,chcr&~0x11000000u);uint32_t d=dmaWord(dma,0x74);if(d&(1u<<(16+ch)))d|=1u<<(24+ch);dmaPut(dma,0x74,dicrRecalc(d));}
static bool otcDma(Bytes& ram,Bytes& dma,uint32_t chcr){uint32_t a=dmaWord(dma,0x60)&0xffffffu,count=dmaWord(dma,0x64)&65535u;if(!count)count=65536;if((chcr&0x603u)!=2u||(a&3)||uint64_t(a)+4>ram.size()||uint64_t(count-1)*4>a)return false;for(uint32_t i=0;i<count;i++){dmaPut(ram,a,i+1==count?0xffffffu:(a-4)&0xffffffu);a=(a-4)&0xffffffu;}dmaPut(dma,0x60,a);dmaPut(dma,0x64,0);dmaFinish(dma,6,chcr);static uint64_t transfers=0;if(++transfers<=32||transfers%256==0)std::cout<<"OTC DMA6 complete entries="<<std::dec<<count<<"\n";return true;}
static bool gpuListDma(GPU& g,const Bytes& ram,Bytes& dma,uint32_t chcr){if((chcr&0x603u)!=0x401u)return false;uint32_t a=dmaWord(dma,0x20)&0xffffffu;static thread_local std::vector<uint32_t> seen;static thread_local uint32_t epoch=0;static thread_local std::vector<uint32_t> words;if(seen.size()!=ram.size()/4){seen.assign(ram.size()/4,0);epoch=0;}if(++epoch==0){std::fill(seen.begin(),seen.end(),0);epoch=1;}words.clear();unsigned packets=0;for(;;){if((a&3)||uint64_t(a)+4>ram.size()||seen[a/4]==epoch)return false;seen[a/4]=epoch;uint32_t tag=dmaWord(ram,a),n=tag>>24;if(uint64_t(a)+4+uint64_t(n)*4>ram.size()||words.size()+n>ram.size()/4)return false;for(unsigned i=0;i<n;i++)words.push_back(dmaWord(ram,a+4+i*4));++packets;a=tag&0xffffffu;if(a&0x800000u)break;}for(auto w:words)g.gp0(w);dmaPut(dma,0x20,a);dmaFinish(dma,2,chcr);static uint64_t transfers=0;if(++transfers<=32||transfers%256==0)std::cout<<"GPU DMA2 list complete packets="<<std::dec<<packets<<" words="<<words.size()<<"\n";return true;}
static bool otcListTest(){Bytes ram(64),dma(128);dmaPut(dma,0x60,12);dmaPut(dma,0x64,3);dmaPut(dma,0x74,0xc00000);if(!otcDma(ram,dma,0x11000002)||dmaWord(ram,12)!=8||dmaWord(ram,8)!=4||dmaWord(ram,4)!=0xffffff||dmaWord(dma,0x68)!=2||(dmaWord(dma,0x74)&0xc0000000u)!=0xc0000000u)return false;GPU g;g.exportOnExit=false;dmaPut(ram,16,0x01ffffff);dmaPut(ram,20,0xe2012345);dmaPut(dma,0x20,16);if(!gpuListDma(g,ram,dma,0x01000401)||g.textureWindow!=0x12345)return false;dmaPut(ram,16,16);dmaPut(dma,0x20,16);return !gpuListDma(g,ram,dma,0x01000401);}
static bool gpuDma(GPU& g,const Bytes& ram,Bytes& dma,uint32_t chcr){
 uint32_t a=dmaWord(dma,0x20)&0xffffffu,bcr=dmaWord(dma,0x24);uint64_t count=uint64_t(bcr&65535)*(bcr>>16);
 if((chcr&0x603u)!=0x201u||!count||(a&3)||uint64_t(a)+count*4>ram.size())return false;
 for(uint64_t i=0;i<count;i++)g.gp0(dmaWord(ram,a+unsigned(i*4)));
 dmaPut(dma,0x20,(a+uint32_t(count*4))&0xffffff);dmaPut(dma,0x24,bcr&65535);dmaPut(dma,0x28,chcr&~0x11000000u);
 dmaFinish(dma,2,chcr);
 static uint64_t transfers=0;if(++transfers<=32||transfers%256==0)std::cout<<"GPU DMA2 complete words="<<std::dec<<count<<" upload remaining="<<(g.total?g.total-g.pos:0)<<"\n";return true;
}
static bool gpuDmaTest(){GPU g;g.exportOnExit=false;Bytes ram(64),dma(128);g.gp0(0xa0000000);g.gp0(0x00020003);g.gp0(0x00010004);dmaPut(ram,0,0x22221111);dmaPut(ram,4,0x44443333);dmaPut(dma,0x24,0x10002);dmaPut(dma,0x74,0x840000);if(!gpuDma(g,ram,dma,0x01000201))return false;return g.total==0&&g.vram[2051]==0x1111&&g.vram[2054]==0x4444&&dmaWord(dma,0x20)==8&&dmaWord(dma,0x24)==2&&dmaWord(dma,0x28)==0x201&&(dmaWord(dma,0x74)&0x84000000u)==0x84000000u;}
static bool rasterTest(){GPU a,b;a.exportOnExit=b.exportOnExit=false;for(unsigned i=0;i<32;i++){GPU::Vertex p{int(i)-8,3,240,40,80,0,0},q{45,int(i)+5,240,40,80,31,0},r{12,48, i&1?80:240,40,80,0,31};unsigned op=(i&2)?2:0;if(i&4){op|=4;for(unsigned j=0;j<32;j++)for(unsigned k=0;k<32;k++)a.vram[(256+j)*1024+64+k]=b.vram[(256+j)*1024+64+k]=0x4210;}a.triangle(p,q,r,op,0x111,0);b.triangleReference(p,q,r,op,0x111,0);if(a.vram!=b.vram||a.pixels!=b.pixels)return false;}return true;}
static bool lineTest(){GPU g;g.exportOnExit=false;for(auto v:{0x420000ffu,0x00010001u,0x00010005u})g.gp0(v);if(g.vram[1025]!=15||g.vram[1028]!=15||g.vram[1029]!=0)return false;for(auto v:{0x500000ffu,0x00020001u,0x0000ff00u,0x00020005u})g.gp0(v);return g.vram[2049]==31&&g.vram[2052]!=0&&g.packet.empty();}
static bool textureTest(){GPU g;g.exportOnExit=false;g.vram[0]=1;g.vram[1]=2;g.vram[2]=3;for(auto w:{0x80000000u,0u,1u,0x10003u})g.gp0(w);if(g.vram[1]!=1||g.vram[2]!=2||g.vram[3]!=3)return false;g.vram[64]=0x21;g.vram[1025]=0x1f;g.vram[1026]=0x3e0;if(g.texel(0,0,1,64)!=0x1f||g.texel(1,0,1,64)!=0x3e0)return false;g.vram[64]=0x0201;if(g.texel(1,0,0x81,64)!=0x3e0)return false;g.vram[64]=0x7c00;if(g.texel(0,0,0x101,0)!=0x7c00)return false;g.gp0(0xe1000101);for(auto w:{0x65000000u,0x000a000au,0u,0x00010001u})g.gp0(w);return g.vram[10250]==0x7c00;}
static bool videoTest(){GPU g;g.exportOnExit=false;g.mode=0x26;g.vertical=(240u<<10);g.videoStep=0;if(g.stat()&0x80000000u)return false;g.videoStep=564480;if(!(g.stat()&0x80000000u)||!(g.stat()&0x2000u))return false;g.videoStep=564480+550000;if(!g.vblank()||(g.stat()&0x80000000u))return false;g.mode=0;g.videoStep=2200;return g.scanline()==1&&(g.stat()&0x80000000u);}
static bool gpuTest(){GPU g;g.exportOnExit=false;g.gp1(0);g.gp1(0x10000007);if(g.readback!=2)return false;g.gp0(0xe2012345);g.gp1(0x10000002);if(g.readback!=0x12345)return false;g.gp0(0xe3001403);g.gp1(0x10000003);if(g.readback!=0x1403)return false;g.gp0(0xe407ffff);g.gp1(0x10000004);if(g.readback!=0x7ffff)return false;g.gp0(0xe53fffff);g.gp1(0x10000005);if(g.readback!=0x3fffff)return false;g.gp1(0x04000002);if((g.stat()&0x62000000u)!=0x42000000u)return false;g.gp1(0);return g.readback==0&&g.textureWindow==0;}
// Diagnostic interpreter, not a native recompiler. Stop on unknown hardware.
static uint32_t bankRead(const Bytes& data,uint32_t bank,uint32_t offset,unsigned n){uint64_t pos=uint64_t(bank)*0x200000+offset;if((n!=1&&n!=2&&n!=4)||(offset&(n-1))||uint64_t(offset)+n>0x200000||pos+n>data.size())throw std::runtime_error("Invalid banked ROM access");uint32_t v=0;for(unsigned i=0;i<n;i++)v|=uint32_t(data[pos+i])<<(8*i);return v;}
static bool bankTest(){Bytes b(0x800000);b[0]=1;b[0x200000]=2;b[0x600000]=3;b[0x600001]=4;try{if(bankRead(b,0,0,1)!=1||bankRead(b,1,0,1)!=2||bankRead(b,3,0,2)!=0x403)return false;bankRead(b,4,0,1);return false;}catch(const std::runtime_error&){return true;}}
void boot(const Bytes& rom,const Bytes& data,bool probe,bool live,uint64_t budget,bool captures,bool turbo){
 LiveWindow window(live);
 std::cout<<"System12Recomp V0.59 diagnostic; ROM writes ignored; 4 MiB RAM; experimental unmapped probe reads; peripheral configuration shadows only\n";
 GPU gpu;if(hardwareRenderer)gpu.enableHardware();GunIO guns;McuProbe mcu;
 uint32_t regs[32]={},pc=0xbfc00000,next=pc+4;bool delaySlot=false;uint64_t exceptions=0;
 Bytes ram(4*1024*1024),scratch(1024),memctl(36),ramcfg(4),spu(512),dma(128),timers(48),exp2(20),shared(0x10000),eeprom(0x1000,0xff); uint32_t bankSelect=0,dmaOffset=0; uint32_t irqMask=0,irqStatus=0; MDEC mdec;GTE gte;uint64_t gteTransfers=0;uint32_t cop0[32]={};cop0[12]=0x00400000;
 uint32_t hi=0,lo=0,cacheControl=0; Bytes isolatedCache(4096);
 uint64_t step=0;uint32_t tracePC[16]={},traceOP[16]={};uint64_t traced=0;uint64_t nopWrites=0,loopVisits=0;
 struct Report{uint64_t& step;uint32_t& pc;uint32_t* pcs;uint32_t* ops;uint64_t& count;uint32_t* regs;Bytes& ram;Bytes& shared;const Bytes& rom;uint64_t& nopWrites;uint64_t& loopVisits;~Report(){std::cout<<"SYSTEM12 nop writes total="<<std::dec<<nopWrites<<" startup loop visits="<<loopVisits<<"\n";std::cout<<"STOP context step="<<std::dec<<step<<" nextPC="<<std::hex<<pc<<"\n";for(unsigned i=0;i<32;i++)std::cout<<"REG r"<<std::dec<<i<<"="<<std::hex<<regs[i]<<"\n";std::ofstream sh("shared-v58.bin",std::ios::binary);sh.write(reinterpret_cast<const char*>(shared.data()),shared.size());for(unsigned a=0x20700;a<0x20d00;a+=4){uint32_t w=0;for(unsigned j=0;j<4;j++)w|=uint32_t(rom[a+j])<<(8*j);std::cout<<"TESTROM "<<std::hex<<(0x1fc00000u+a)<<" OP "<<w<<"\n";}std::ofstream dump("ram-v58.bin",std::ios::binary);dump.write(reinterpret_cast<const char*>(ram.data()),ram.size());for(unsigned a=0x7000;a<0x70c0;a+=4){uint32_t w=0;for(unsigned j=0;j<4;j++)w|=uint32_t(ram[a+j])<<(8*j);std::cout<<"ROUTINE "<<std::hex<<a<<" OP "<<w<<"\n";}if(rom.size()>=0x4380){std::cout<<"REFERENCE bytes ";for(unsigned a=0x433c;a<0x4346;a++)std::cout<<std::hex<<unsigned(rom[a])<<" ";std::cout<<" ASCII ";for(unsigned a=0x433c;a<0x4346;a++)std::cout<<char(rom[a]>=32&&rom[a]<127?rom[a]:46);std::cout<<"\n";for(unsigned a=0x21c0;a<0x22c0;a+=4){uint32_t w=0;for(unsigned j=0;j<4;j++)w|=uint32_t(rom[a+j])<<(8*j);std::cout<<"CALLER "<<std::hex<<(0xbfc00000u+a)<<" OP "<<w<<"\n";}}uint64_t start=count>16?count-16:0;for(uint64_t i=start;i<count;i++)std::cout<<"TAIL "<<std::dec<<i<<" PC "<<std::hex<<pcs[i%16]<<" OP "<<ops[i%16]<<"\n";}} report{step,pc,tracePC,traceOP,traced,regs,ram,shared,rom,nopWrites,loopVisits};
 unsigned pending=0;uint32_t pendingValue=0;
 uint32_t inputReadPC=pc;
 auto read=[&](uint32_t a,unsigned n)->uint32_t{if(a==0xfffe0130&&n==4)return cacheControl;
 a&=0x1fffffff;
 if(a>=0x1f080000&&a<0x1f084000){auto value=sharedRead(shared,a-0x1f080000,n);if(inputTrace&&mcu.phase==2){static uint64_t counts[0x4000]={};auto &count=counts[a-0x1f080000];if(++count<=4||(count%65536)==0)std::cout<<"INPUT shared read PC="<<std::hex<<inputReadPC<<" offset="<<(a-0x1f080000)<<" size="<<std::dec<<n<<" value="<<std::hex<<value<<" count="<<std::dec<<count<<"\n";}return value;}
 if(n==2&&!(a&1)&&(a&~0x800000u)>=0x1f780000u&&(a&~0x800000u)<0x1f780010u)return guns.read((a&~0x800000u)-0x1f780000u);
 if(n==4&&a==0x1f801824)return mdec.status();
 if(n==4&&a==0x1f801820)throw std::runtime_error("MDEC data read not implemented");
 if(n==4&&a==0x1f801814)return gpu.stat();if(n==4&&a==0x1f801810)return gpu.readback;
 if((n==2||n==4)&&(a==0x1f801070||a==0x1f801074))return a==0x1f801070?irqStatus:irqMask;
 const Bytes* b=nullptr;size_t off=0;
 if(a<ram.size()){b=&ram;off=a;}
 else if(a>=0x1f080000&&a<0x1f084000){b=&shared;off=a-0x1f080000;}
 else if(a>=0x1f140000&&a<0x1f141000){b=&eeprom;off=a-0x1f140000;}
 else if(a>=0x1f800000&&a<0x1f800400){b=&scratch;off=a-0x1f800000;}
 else if(a>=0x1f801000&&a<0x1f801024){b=&memctl;off=a-0x1f801000;}
 else if(a>=0x1f801060&&a<0x1f801064){b=&ramcfg;off=a-0x1f801060;}
 else if(a>=0x1f801c00&&a<0x1f801e00){b=&spu;off=a-0x1f801c00;}
 else if(a>=0x1f801080&&a<0x1f801100){b=&dma;off=a-0x1f801080;}
 else if(a>=0x1f801100&&a<0x1f801130){b=&timers;off=a-0x1f801100;}
 else if(a>=0x1f802020&&a<0x1f802034){b=&exp2;off=a-0x1f802020;}
 else if(a>=0x1fc00000){b=&rom;off=a-0x1fc00000;}
 if(a==0x1f000000&&(n==2||n==4)){std::cout<<"SYSTEM12 bank register open-bus read (provisional)\n";return n==2?0xffffu:0xffffffffu;}
 if(a>=0x1fa00000&&a<0x1fc00000)return bankRead(data,bankSelect,a-0x1fa00000,n);
 if(!b&&a>=0x00400000u&&a<0x01000000u&&n==1){std::cout<<"RAM probe unmapped byte "<<std::hex<<a<<" PC "<<pc<<" -> ff (experimental)\n";return 0xff;}if(!b||off+n>b->size()||(a&(n-1))){std::ostringstream msg;msg<<"unmapped or unaligned read 0x"<<std::hex<<a<<" width "<<std::dec<<n;throw std::runtime_error(msg.str());}
 uint32_t v=0;for(unsigned i=0;i<n;i++)v|=uint32_t((*b)[off+i])<<(8*i);return v;};
 const auto started=std::chrono::steady_clock::now();uint64_t sharedLoopVisits=0,displayNs=0;
 VirtualClock clock;auto paceEpoch=std::chrono::steady_clock::now();uint64_t paceFrame=0;std::cout<<"Frame pacing: "<<(live&&!turbo?"60 Hz":"unlimited")<<"\n";uint64_t delivered=0,irqWrites=0,configWrites=0,dicrWrites=0,waitVisits=0,frameWaitVisits=0;
 for(step=0;step<budget;step++){
 if(live&&(step%16384==0)&&!window.pump()){std::cout<<"Window closed\\n";return;}
 gpu.videoStep=step;uint64_t previousFrame=clock.frames;clock.tick(step,irqStatus);
 if(live&&clock.frames!=previousFrame){
 if(!turbo){using namespace std::chrono;auto now=steady_clock::now();auto target=paceEpoch+duration_cast<steady_clock::duration>(duration<double>(double(clock.frames-paceFrame)/60.0));if(now>target+milliseconds(100)){paceEpoch=now;paceFrame=clock.frames;target=now;}while(now<target){if(!window.pump()){std::cout<<"Window closed during pacing\n";return;}if(target-now>milliseconds(2))std::this_thread::sleep_until(std::min(target-milliseconds(1),now+milliseconds(3)));else std::this_thread::yield();now=steady_clock::now();}}
 auto t=std::chrono::steady_clock::now();window.present(gpu,!turbo);displayNs+=std::chrono::duration_cast<std::chrono::nanoseconds>(std::chrono::steady_clock::now()-t).count();}
 if(captures&&clock.frames!=previousFrame&&clock.frames%180==0){gpu.sync();gpu.displayDump("display-v58-frame-"+std::to_string(clock.frames)+".bmp");}
 if(irqPending(cop0,irqStatus,irqMask)&&!delaySlot){
 if(pending){regs[pending]=pendingValue;pending=0;}regs[0]=0;
 uint32_t interrupted=pc;pc=enterException(cop0,pc,false,0);next=pc+4;delaySlot=false;++exceptions;
 if(++delivered<=64||delivered%256==0)std::cout<<"IRQ delivery "<<std::dec<<delivered<<" frame="<<clock.frames<<" PC="<<std::hex<<interrupted<<" I_STAT="<<irqStatus<<" I_MASK="<<irqMask<<" EPC="<<cop0[14]<<"\n";
 }
 uint32_t p=pc,phys=p&0x1fffffff;inputReadPC=p;
 if(mcu.tick(shared,p,regs,probe)<0){std::cout<<"STOP MCU polling PC "<<std::hex<<p<<"\n";return;}
 if(phys==0x1fc20a84)std::cout<<"STRESS entry ROM flag="<<std::hex<<read(0x1fc24000,2)<<" s1="<<regs[17]<<" s2="<<regs[18]<<"\n";
 if(phys==0x1fc209d0)std::cout<<"FINITE shared test completed errors="<<std::hex<<regs[18]<<" iterations="<<regs[17]<<"\n";
 if(probe&&phys==0x1fc20a84){std::cout<<"EXPERIMENTAL: skip unbounded stress loop, not a hardware fix; resume at 1fc20b54 with v0=1fc20000\n";regs[2]=0x1fc20000;pc=0x1fc20b54;next=pc+4;continue;}
 if(phys==0x1fc20b4c&&regs[17]==0xfffe)std::cout<<"STRESS approaching 16-bit overflow; unconditional outer jump\n";
 if(phys==0x1fc20b34||phys==0x1fc209a8){std::cout<<"STOP firmware diagnostic error loop; s1="<<std::hex<<regs[17]<<" s2="<<regs[18]<<"\n";return;}
 if(phys==0x1fc20adc||phys==0x1fc20ae8||phys==0x1fc20984||phys==0x1fc20990)std::cout<<"SHARED raw="<<std::hex<<sharedRead(shared,regs[3]-0x1f080000,2)<<" SHARED mismatch PC="<<std::hex<<p<<" address="<<regs[3]<<" expected="<<regs[17]<<" next="<<regs[5]<<" actual_or_masked="<<regs[2]<<" errors="<<regs[18]<<"\n";
 // Fast instruction fetch for ordinary RAM and ROM; preserve MMIO and alignment fallback.
 const uint8_t* fetch=nullptr;
 if(!(phys&3)){if(phys<ram.size()&&ram.size()-phys>=4)fetch=ram.data()+phys;else if(phys>=0x1fc00000u&&uint64_t(phys-0x1fc00000u)+4<=rom.size())fetch=rom.data()+(phys-0x1fc00000u);}
 uint32_t w=fetch?(uint32_t(fetch[0])|(uint32_t(fetch[1])<<8)|(uint32_t(fetch[2])<<16)|(uint32_t(fetch[3])<<24)):read(p,4),op=w>>26,s=(w>>21)&31,t=(w>>16)&31,d=(w>>11)&31,imm=w&65535,si=imm|(imm&0x8000?0xffff0000u:0);
 if((p&0x1fffffff)==0x1fc2083c){++loopVisits;if(loopVisits==1||loopVisits%100000==0)std::cout<<"STARTUP loop visits="<<std::dec<<loopVisits<<" remaining="<<regs[17]<<" step="<<step<<"\n";}
 if((p&0x1fffffff)==0x1fc20acc){++sharedLoopVisits;if(sharedLoopVisits==1||sharedLoopVisits%10000000==0){std::cout<<"SHARED loop visits="<<std::dec<<sharedLoopVisits;for(unsigned i=2;i<32;i++)std::cout<<" r"<<std::dec<<i<<"="<<std::hex<<regs[i];std::cout<<"\n";}}
 if(p==0x803161a4u){++frameWaitVisits;if(frameWaitVisits<=8||frameWaitVisits%4194304==0)std::cout<<"FRAME WAIT step="<<std::dec<<step<<" visits="<<frameWaitVisits<<" frame="<<clock.frames<<" scratch30="<<std::hex<<unsigned(scratch[0x30])<<" gp="<<regs[28]<<" ra="<<regs[31]<<" I_STAT="<<irqStatus<<" I_MASK="<<irqMask<<" SR="<<cop0[12]<<" CAUSE="<<cop0[13]<<" DICR="<<dmaWord(dma,0x74)<<" delivered="<<std::dec<<delivered<<"\n";}
 if(p==0x803164d4u&&++waitVisits<=8)std::cout<<"WAIT PC="<<std::hex<<p<<" gp="<<regs[28]<<" ra="<<regs[31]<<" I_STAT="<<irqStatus<<" I_MASK="<<irqMask<<"\n";
 if(step&&step%25000000==0){double elapsed=std::chrono::duration<double>(std::chrono::steady_clock::now()-started).count();std::cout<<"PROGRESS step="<<std::dec<<step<<" MIPS="<<(elapsed>0?step/elapsed/1000000.0:0)<<" polygon_ms="<<gpu.rasterNs/1000000<<" present_ms="<<displayNs/1000000<<" GPUSTAT="<<std::hex<<gpu.stat()<<std::dec<<" scanline="<<gpu.scanline()<<" frames="<<clock.frames<<" frameWaitVisits="<<frameWaitVisits<<" delivered="<<delivered<<" waitVisits="<<waitVisits<<" PC="<<std::hex<<p;for(unsigned i=16;i<24;i++)std::cout<<" s"<<std::dec<<(i-16)<<"="<<std::hex<<regs[i];std::cout<<"\n";}
 // Collapse verified four-instruction idle loops, stopping before every observable event.
 if(p==0x803161a4u && next==p+4 && !delaySlot && !pending && regs[28]==0x1f800000u && scratch[0x30] && w==0x93820030u && !irqPending(cop0,irqStatus,irqMask) && step>256 && step%25000000!=0 && (!live||step%16384!=0)){
 if(read(p+4,4)==0 && read(p+8,4)==0x1440fffdu && read(p+12,4)==0){
 uint64_t limit=std::min(budget,clock.next);limit=std::min(limit,(step/25000000+1)*25000000);
 if(live)limit=std::min(limit,(step/16384+1)*16384);
 uint64_t logLimit=(frameWaitVisits/4194304+1)*4194304;
 uint64_t loops=limit>step?std::min((limit-step)/4,logLimit-frameWaitVisits):0;
 if(loops>=4){regs[2]=scratch[0x30];regs[0]=0;frameWaitVisits+=loops-1;
 for(unsigned k=0;k<16;k++){tracePC[(traced+loops*4-16+k)%16]=p+(k%4)*4;traceOP[(traced+loops*4-16+k)%16]=(k%4==0)?0x93820030u:(k%4==2)?0x1440fffdu:0;}
 traced+=loops*4;step+=loops*4-1;continue;}
 }}
 tracePC[traced%16]=p;traceOP[traced%16]=w;++traced;
 bool inDelay=delaySlot;delaySlot=(op>=2&&op<=7)||(op==1&&(t==0||t==1||t==16||t==17))||(op==0&&((w&63)==8||(w&63)==9));pc=next;next=pc+4;
 if(step<256)std::cout<<"STEP "<<std::dec<<step<<" PC "<<std::hex<<p<<" OP "<<w<<"\n";
 uint32_t rs=regs[s],rt=regs[t];if((p&0x1fffffff)>=0x7000&&(p&0x1fffffff)<0x70c0&&step>=169346)std::cout<<"COMPARE step="<<std::dec<<step<<" PC="<<std::hex<<p<<" OP="<<w<<" a0="<<regs[4]<<" a1="<<regs[5]<<" a2="<<regs[6]<<" v0="<<regs[2]<<" v1="<<regs[3]<<"\n";uint32_t mergeRt=(pending&&pending==t)?pendingValue:rt;if(pending)regs[pending]=pendingValue;pending=0;
 switch(op){
 case 0: switch(w&63){
 case 0:regs[d]=rt<<((w>>6)&31);break;
 case 2:regs[d]=rt>>((w>>6)&31);break;
 case 3:regs[d]=uint32_t(int32_t(rt)>>((w>>6)&31));break;
 case 4:regs[d]=rt<<(rs&31);break;
 case 6:regs[d]=rt>>(rs&31);break;
 case 7:regs[d]=uint32_t(int32_t(rt)>>(rs&31));break;
 case 8:next=rs;break;
 case 9:regs[d]=p+8;next=rs;break;
 case 0x0c:case 0x0d:{unsigned code=(w&63)==12?8:9;pc=enterException(cop0,p,inDelay,code);next=pc+4;delaySlot=false;++exceptions;if(exceptions<=64||exceptions%100000==0)std::cout<<"EXCEPTION code="<<std::dec<<code<<" count="<<exceptions<<" PC="<<std::hex<<p<<" EPC="<<cop0[14]<<" Cause="<<cop0[13]<<" Status="<<cop0[12]<<" vector="<<pc<<" a0="<<regs[4]<<"\n";break;}
 case 0x10:regs[d]=hi;break;
 case 0x11:hi=rs;break;
 case 0x12:regs[d]=lo;break;
 case 0x13:lo=rs;break;
 case 0x18:case 0x19:{uint64_t v=(w&63)==0x18?uint64_t(int64_t(int32_t(rs))*int64_t(int32_t(rt))):uint64_t(rs)*rt;hi=uint32_t(v>>32);lo=uint32_t(v);break;}
 case 0x1a:if(!rt){lo=int32_t(rs)<0?1:0xffffffffu;hi=rs;}else if(rs==0x80000000u&&rt==0xffffffffu){lo=rs;hi=0;}else{lo=uint32_t(int32_t(rs)/int32_t(rt));hi=uint32_t(int32_t(rs)%int32_t(rt));}break;
 case 0x1b:lo=rt?rs/rt:0xffffffffu;hi=rt?rs%rt:rs;break;
 case 0x20:{uint32_t v=rs+rt;if((~(rs^rt)&(rs^v)&0x80000000u)!=0){std::cout<<"STOP ADD overflow PC "<<p<<"\n";return;}regs[d]=v;break;}
 case 0x22:{uint32_t v=rs-rt;if(((rs^rt)&(rs^v)&0x80000000u)!=0){std::cout<<"STOP SUB overflow PC "<<p<<"\n";return;}regs[d]=v;break;}
 case 0x21:regs[d]=rs+rt;break;
 case 0x23:regs[d]=rs-rt;break;
 case 0x24:regs[d]=rs&rt;break;
 case 0x25:regs[d]=rs|rt;break;
 case 0x26:regs[d]=rs^rt;break;
 case 0x27:regs[d]=~(rs|rt);break;
 case 0x2a:regs[d]=int32_t(rs)<int32_t(rt);break;
 case 0x2b:regs[d]=rs<rt;break;
 default:std::cout<<"STOP SPECIAL "<<w<<" PC "<<p<<"\n";return;}break;
 case 1:if(t==0||t==1||t==16||t==17){if(t>=16)regs[31]=p+8;if((int32_t(rs)<0)==((t&1)==0))next=p+4+(si<<2);}else{std::cout<<"STOP REGIMM "<<w<<"\n";return;}break;
 case 2:case 3:if(op==3)regs[31]=p+8;next=((p+4)&0xf0000000)|((w&0x3ffffff)<<2);break;
 case 4:case 5:if((rs==rt)==(op==4))next=p+4+(si<<2);break;
 case 8:{uint32_t v=rs+si;if((~(rs^si)&(rs^v)&0x80000000u)!=0){std::cout<<"STOP ADDI overflow PC "<<p<<"\n";return;}regs[t]=v;break;}
 case 9:regs[t]=rs+si;break;
 case 12:regs[t]=rs&imm;break;
 case 13:regs[t]=rs|imm;break;
 case 15:regs[t]=imm<<16;break;
 case 34:case 38:{uint32_t a=rs+si,k=a&3,v=read(a&~3u,4);
 if(op==34){unsigned sh=(3-k)*8;pendingValue=(mergeRt&(0x00ffffffu>>(k*8)))|(v<<sh);}
 else{unsigned sh=k*8;pendingValue=(mergeRt&(uint32_t(0xffffff00u)<<( (3-k)*8)))|(v>>sh);}
 pending=t;break;}
 case 32:case 33:case 35:case 36:case 37:{
 unsigned n=op==35?4:(op==33||op==37?2:1);uint32_t a=rs+si,v=0;
 if((cop0[12]&0x10000u)&&a<0xa0000000u&&(a&0x1fffffff)<ram.size()){if(a&(n-1))throw std::runtime_error("unaligned isolated load");for(unsigned i=0;i<n;i++)v|=uint32_t(isolatedCache[(a+i)&4095])<<(8*i);}
 else v=read(a,n);
 if(op==32&&(v&128))v|=0xffffff00u;if(op==33&&(v&32768))v|=0xffff0000u;
 pending=t;pendingValue=v;break;}
 case 10:regs[t]=int32_t(rs)<int32_t(si);break;
 case 11:regs[t]=rs<si;break;
 case 14:regs[t]=rs^imm;break;
 case 6:case 7:if(op==6?int32_t(rs)<=0:int32_t(rs)>0)next=p+4+(si<<2);break;
 case 18:{if(!(cop0[12]&0x40000000u)){std::cout<<"STOP COP2 disabled PC "<<p<<"\n";return;}if(s==0||s==2){pending=t;pendingValue=s==0?gte.read(d):gte.ctrl[d];}else if(s==4)gte.write(d,rt);else if(s==6)gte.control(d,rt);else if(s>=16&&gte.command(w)){if(gteTransfers<128)std::cout<<"GTE geometry "<<std::hex<<w<<" PC "<<p<<"\n";}else{std::cout<<"STOP GTE command "<<std::hex<<w<<" PC "<<p<<"\n";return;}if(++gteTransfers<=64)std::cout<<"GTE transfer s="<<std::hex<<s<<" reg="<<d<<" value="<<(s==0||s==2?pendingValue:rt)<<" PC "<<p<<"\n";break;}
 case 50:{uint32_t a=rs+si;if(a&3){std::cout<<"STOP unaligned LWC2\n";return;}gte.write(t,read(a,4));break;}
 case 58:{uint32_t a=rs+si;if(!gteStore(ram,scratch,a,gte.read(t))){std::cout<<"STOP SWC2 outside aligned RAM/scratch "<<std::hex<<a<<" PC "<<p<<"\n";return;}break;}
 case 16:if(s==0){pending=t;pendingValue=cop0[d];}else if(s==4){if(d==13)cop0[d]=(cop0[d]&~0x300u)|(rt&0x300u);else cop0[d]=rt;}else if(w==0x42000010u)cop0[12]=(cop0[12]&~15u)|((cop0[12]>>2)&15u);else {std::cout<<"STOP COP0 "<<w<<"\n";return;}break;
 case 42:case 46:{uint32_t va=rs+si;
 if(!partialStore(ram,scratch,isolatedCache,va,rt,op==42,(cop0[12]&0x10000u)!=0)){std::cout<<"STOP partial store address "<<std::hex<<va<<" PC "<<p<<"\n";return;}break;}
 case 40:case 41:case 43:{uint32_t va=rs+si,a=va&0x1fffffff;unsigned n=op==43?4:(op==41?2:1);
 if(n==2&&!(a&1)&&(a&~0x800000u)>=0x1f788000u&&(a&~0x800000u)<0x1f788004u){guns.write((a&~0x800000u)-0x1f788000u,uint16_t(rt));break;}
 if(n==4&&a==0x1f801824){mdec.writeControl(rt);std::cout<<"MDEC control "<<std::hex<<rt<<" status "<<mdec.status()<<" PC "<<p<<"\n";break;}
 if(n==4&&a==0x1f801820){if(!mdec.input(rt)){std::cout<<"STOP MDEC command "<<std::hex<<rt<<" PC "<<p<<"\n";return;}std::cout<<"MDEC input "<<std::hex<<rt<<" remaining "<<mdec.remaining<<"\n";break;}
 if(n==4&&a==0x1f801814){gpu.gp1(rt);break;}if(n==4&&a==0x1f801810){gpu.gp0(rt);break;}
 if(va==0xfffe0130&&n==4){cacheControl=rt;std::cout<<"CACHE control "<<std::hex<<rt<<" PC "<<p<<"\n";break;}
 if((cop0[12]&0x10000u)&&va<0xa0000000u&&a<ram.size()){if(a&(n-1))throw std::runtime_error("unaligned isolated store");for(unsigned i=0;i<n;i++)isolatedCache[(a+i)&4095]=uint8_t(rt>>(8*i));break;}Bytes* b=nullptr;size_t off=0;
 if(a<ram.size()){b=&ram;off=a;}
 else if(a>=0x1f080000&&a<0x1f084000){b=&shared;off=a-0x1f080000;}
 else if(a>=0x1f140000&&a<0x1f141000){b=&eeprom;off=a-0x1f140000;}
 else if(a>=0x1f800000&&a<0x1f800400){b=&scratch;off=a-0x1f800000;}
 else if(a>=0x1f801000&&a<0x1f801024){b=&memctl;off=a-0x1f801000;}
 else if(a>=0x1f801060&&a<0x1f801064){b=&ramcfg;off=a-0x1f801060;}
 else if(a>=0x1f801c00&&a<0x1f801e00){b=&spu;off=a-0x1f801c00;}
 else if(a>=0x1f801080&&a<0x1f801100){b=&dma;off=a-0x1f801080;}
 else if(a>=0x1f801100&&a<0x1f801130){b=&timers;off=a-0x1f801100;}
 else if(a>=0x1f802020&&a<0x1f802034){b=&exp2;off=a-0x1f802020;}
 // PSX POST output; historical MAME System 12 maps this word as write-no-op.
 if(a>=0x1f802040&&a+n<=0x1f802044&&!(a&(n-1))){std::cout<<"POST write "<<std::hex<<a<<" = "<<rt<<" PC "<<p<<" step "<<std::dec<<step<<"\n";break;}
 if((n==2||n==4)&&(a==0x1f801070||a==0x1f801074)){if(a==0x1f801070)irqStatus&=rt;else irqMask=rt&0x7ff;if(++irqWrites<=128||irqWrites%65536==0)std::cout<<"IRQ config "<<std::hex<<a<<" = "<<rt<<" PC "<<p<<"\n";break;}
 if(b==&dma&&off>=0x74&&off+n<=0x78&&!(a&(n-1))){unsigned shift=unsigned(off-0x74)*8;uint32_t mask=n==4?0xffffffffu:((1u<<(n*8))-1u)<<shift;uint32_t old=dmaWord(dma,0x74),d=dicrWrite(old,rt<<shift,mask);dmaPut(dma,0x74,d);if(!(old&0x80000000u)&&(d&0x80000000u))irqStatus|=8;if(++dicrWrites<=128||dicrWrites%65536==0)std::cout<<"DICR write "<<std::hex<<old<<" -> "<<d<<" value="<<rt<<" PC "<<p<<"\n";break;}
 if(b==&dma&&n==4&&off==8&&(rt&0x01000000u)){if(!mdecDma(mdec,ram,dma,rt)){std::cout<<"STOP unsupported MDEC DMA0 "<<std::hex<<rt<<"\n";return;}if(dmaWord(dma,0x74)&0x80000000u)irqStatus|=8;std::cout<<"MDEC DMA0 complete remaining "<<std::hex<<mdec.remaining<<"\n";break;}
 if(b==&dma&&n==4&&off==0x28&&(rt&0x01000000u)){if(!(((rt>>9)&3)==2?gpuListDma(gpu,ram,dma,rt):gpuDma(gpu,ram,dma,rt))){std::cout<<"STOP unsupported GPU DMA2 "<<std::hex<<rt<<"\n";return;}if(dmaWord(dma,0x74)&0x80000000u)irqStatus|=8;break;}
 if(b==&dma&&n==4&&off==0x68&&(rt&0x01000000u)){if(!otcDma(ram,dma,rt)){std::cout<<"STOP unsupported OTC DMA6 "<<std::hex<<rt<<"\n";return;}if(dmaWord(dma,0x74)&0x80000000u)irqStatus|=8;break;}
 if(b==&dma&&n==4&&(off%16)==8&&off<112&&(rt&0x01000000u)){std::cout<<"STOP DMA start not implemented channel "<<std::dec<<off/16<<" control "<<std::hex<<rt<<" PC "<<p<<"\n";return;}
 if(b==&spu&&off==0x1a8){std::cout<<"STOP SPU transfer not implemented PC "<<p<<"\n";return;}
 if(!(a&(n-1))&&((a>=0x1f1bff08&&uint64_t(a)+n<=0x1f1bff10)||(a>=0x1f008000&&uint64_t(a)+n<=0x1f008004)||(a>=0x1f010000&&uint64_t(a)+n<=0x1f010004)||(a>=0x1f018000&&uint64_t(a)+n<=0x1f018004))){++nopWrites;if(nopWrites<=16||nopWrites%100000==0)std::cout<<"SYSTEM12 nop write "<<std::hex<<a<<" = "<<rt<<" count="<<std::dec<<nopWrites<<"\n";break;}
 if(a==0x1f000000&&(n==2||n==4)){bankSelect=rt&0xffff;std::cout<<"SYSTEM12 bank raw "<<std::hex<<bankSelect<<"\n";break;}
 if(a>=0x1f700000&&uint64_t(a)+n<=0x1f710000&&!(a&(n-1))){dmaOffset=a-0x1f700000;std::cout<<"SYSTEM12 DMA raw offset "<<std::hex<<dmaOffset<<" data "<<rt<<"\n";break;}
 if(a>=0x1f080000&&a<0x1f084000){unsigned off=a-0x1f080000;if(inputTrace&&mcu.phase==2){static uint64_t writes[0x4000]={};auto &count=writes[off];if(++count<=8)std::cout<<"INPUT shared write PC="<<std::hex<<p<<" offset="<<off<<" size="<<std::dec<<n<<" value="<<std::hex<<rt<<" count="<<std::dec<<count<<"\\n";}sharedWrite(shared,off,n,rt);break;}
 if(a>=0x1fc00000u&&uint64_t(a-0x1fc00000u)+n<=rom.size()&&!(a&(n-1))){std::cout<<"ROM write ignored "<<std::hex<<a<<" = "<<rt<<" PC "<<p<<"\n";break;}if(b&&off+n<=b->size()&&!(a&(n-1))){for(unsigned i=0;i<n;i++)(*b)[off+i]=uint8_t(rt>>(8*i));if((b==&memctl||b==&ramcfg||b==&spu||b==&dma||b==&timers||b==&exp2)&&(++configWrites<=256||configWrites%65536==0))std::cout<<"CONFIG shadow "<<std::hex<<a<<" = "<<rt<<" PC "<<p<<"\n";break;}std::cout<<"WRITE "<<std::hex<<a<<" = "<<rt<<" PC "<<p<<"\n";if(n!=4||a!=0x1f801814){std::cout<<"STOP unmapped write\n";return;}std::cout<<"Observed initialization write (no device side effects)\n";break;}
 default:std::cout<<"STOP unsupported opcode "<<std::hex<<op<<" at "<<p<<"\n";return;
 }regs[0]=0;
 }std::cout<<"STOP budget PC "<<std::hex<<pc<<"\n";
}

#ifdef _WIN32
static int d3dProbe(){
 using Microsoft::WRL::ComPtr;
 ComPtr<ID3D11Device> dev;ComPtr<ID3D11DeviceContext> ctx;D3D_FEATURE_LEVEL level;
 D3D_FEATURE_LEVEL requested[]={D3D_FEATURE_LEVEL_11_0};
 auto check=[](HRESULT hr,const char* stage){if(FAILED(hr))throw std::runtime_error(std::string(stage)+" HRESULT="+std::to_string(uint32_t(hr)));};
 check(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,requested,1,D3D11_SDK_VERSION,&dev,&level,&ctx),"D3D11 hardware device");
 ComPtr<IDXGIDevice> dx;check(dev.As(&dx),"DXGI device");ComPtr<IDXGIAdapter> adapter;check(dx->GetAdapter(&adapter),"DXGI adapter");DXGI_ADAPTER_DESC desc{};check(adapter->GetDesc(&desc),"adapter description");std::wcout<<L"D3D11 adapter: "<<desc.Description<<L"\n";
 const char shader[]=R"(
 RWStructuredBuffer<uint> dst:register(u0);
 cbuffer Params:register(b0){uint op,page,clut,status;uint tw,offsetX,offsetY,pad;}
 uint getPixel(uint x,uint y){return dst[(y&511)*1024+(x&1023)];}
 int edge(int2 a,int2 b,int2 p){return (b.x-a.x)*(p.y-a.y)-(b.y-a.y)*(p.x-a.x);}
 [numthreads(8,8,1)] void main(uint3 id:SV_DispatchThreadID){
 int2 p=int2(id.xy),a=int2(3,5),b=int2(60,12),c=int2(18,57);
 int u=edge(b,c,p),v=edge(c,a,p),z=edge(a,b,p),area=edge(a,b,c);
 if(u<0||v<0||z<0)return;
 uint3 rgb=uint3(u*240+v*40+z*80,u*40+v*240+z*80,u*80+v*40+z*240)/uint(area);
 uint t=0;bool textured=(op&4)!=0;
 if(textured){
 uint tx=(v*31)/area,ty=(z*31)/area,mx=(tw&31)*8,my=((tw>>5)&31)*8;
 tx=((tx&~mx)|(((tw>>10)&31)*8&mx))&255;ty=((ty&~my)|(((tw>>15)&31)*8&my))&255;
 uint bx=(page&15)*64,by=((page>>4)&1)*256,depth=(page>>7)&3;
 if(depth>=2)t=getPixel(bx+tx,by+ty);else{uint index=depth==0?(getPixel(bx+tx/4,by+ty)>>((tx&3)*4))&15:(getPixel(bx+tx/2,by+ty)>>((tx&1)*8))&255;t=getPixel((clut&63)*16+index,(clut>>6)&511);}
 if(t==0)return;
 uint3 tex=uint3(t&31,(t>>5)&31,(t>>10)&31);rgb=(op&1)?tex:min(uint3(31,31,31),tex*rgb/128);
 }else rgb>>=3;
 uint address=(id.y+offsetY)*1024+id.x+offsetX,old=dst[address];if((status&4096)&&(old&32768))return;
 if((op&2)&&(!textured||(t&32768))){int3 aa=int3(old&31,(old>>5)&31,(old>>10)&31),bb=int3(rgb);uint mode=(page>>5)&3;int3 k=mode==0?(aa>>1)+(bb>>1):mode==1?aa+bb:mode==2?aa-bb:aa+(bb>>2);rgb=uint3(clamp(k,0,31));}
 dst[address]=rgb.x|(rgb.y<<5)|(rgb.z<<10)|(t&32768)|((status&2048)?32768:0);
 })";
 ComPtr<ID3DBlob> code,errors;HRESULT hr=D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"main","cs_5_0",D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors);if(FAILED(hr)&&errors)std::cerr<<static_cast<const char*>(errors->GetBufferPointer())<<"\n";check(hr,"compute compile");
 ComPtr<ID3D11ComputeShader> cs;check(dev->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&cs),"compute shader");
 constexpr unsigned count=1024*512;
 GPU ref;ref.exportOnExit=false;for(unsigned y=0;y<512;y++)for(unsigned x=0;x<1024;x++)ref.vram[y*1024+x]=uint16_t((x*31+y*73)^((x+y)%3?0x8000:0));
 std::vector<uint32_t> initial(ref.vram.begin(),ref.vram.end());
 D3D11_BUFFER_DESC bd{};bd.ByteWidth=count*4;bd.Usage=D3D11_USAGE_DEFAULT;bd.BindFlags=D3D11_BIND_UNORDERED_ACCESS;bd.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_STRUCTURED;bd.StructureByteStride=4;
 D3D11_SUBRESOURCE_DATA init{};init.pSysMem=initial.data();
 ComPtr<ID3D11Buffer> buffer,staging,params;check(dev->CreateBuffer(&bd,&init,&buffer),"VRAM buffer");
 D3D11_UNORDERED_ACCESS_VIEW_DESC ud{};ud.Format=DXGI_FORMAT_UNKNOWN;ud.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;ud.Buffer.NumElements=count;ComPtr<ID3D11UnorderedAccessView> uav;check(dev->CreateUnorderedAccessView(buffer.Get(),&ud,&uav),"VRAM UAV");
 bd.Usage=D3D11_USAGE_STAGING;bd.BindFlags=0;bd.CPUAccessFlags=D3D11_CPU_ACCESS_READ;bd.MiscFlags=0;bd.StructureByteStride=0;check(dev->CreateBuffer(&bd,nullptr,&staging),"readback buffer");
 bd={};bd.ByteWidth=32;bd.Usage=D3D11_USAGE_DEFAULT;bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;check(dev->CreateBuffer(&bd,nullptr,&params),"parameters");
 ctx->CSSetShader(cs.Get(),nullptr,0);ID3D11Buffer* cb[]={params.Get()};ctx->CSSetConstantBuffers(0,1,cb);ID3D11UnorderedAccessView* views[]={uav.Get()};ctx->CSSetUnorderedAccessViews(0,1,views,nullptr);
 for(unsigned i=0;i<64;i++){unsigned depth=i%3,blend=(i/3)%4,op=(i&1?4:0)|(i&2?2:0)|(i&4?1:0),page=8|16|(depth<<7)|(blend<<5),clut=480*64,st=(i&8?2048:0)|(i&16?4096:0),tw=(i&32)?0x8421:0,xx=(i%8)*64,yy=((i/8)%4)*64;uint32_t p[]={op,page,clut,st,tw,xx,yy,0};ctx->UpdateSubresource(params.Get(),0,nullptr,p,0,0);ctx->Dispatch(8,8,1);ref.status=st;ref.textureWindow=tw;ref.triangleReference({int(xx+3),int(yy+5),240,40,80,0,0},{int(xx+60),int(yy+12),40,240,40,31,0},{int(xx+18),int(yy+57),80,80,240,0,31},op,page,clut);}
 views[0]=nullptr;ctx->CSSetUnorderedAccessViews(0,1,views,nullptr);ctx->CopyResource(staging.Get(),buffer.Get());
 D3D11_MAPPED_SUBRESOURCE map{};check(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&map),"readback");
 unsigned mismatches=0;auto p=static_cast<const uint32_t*>(map.pData);for(unsigned i=0;i<count;i++)if(p[i]!=ref.vram[i]){if(mismatches<8)std::cout<<"Mismatch "<<i<<" GPU="<<std::hex<<p[i]<<" CPU="<<ref.vram[i]<<std::dec<<"\n";++mismatches;}ctx->Unmap(staging.Get(),0);std::cout<<"D3D11 VRAM probe: 64 triangles, "<<count<<" pixels, mismatches="<<mismatches<<"\n";return mismatches?1:0;
}
#endif
static int inspectH8Rom(const std::filesystem::path& path){
 auto raw=load(path);if(raw.size()!=0x80000)throw std::runtime_error("H8 ROM must be exactly 512 KiB");
 auto actual=crc(raw);if(actual!=0xf8c459f2u)throw std::runtime_error("H8 ROM CRC mismatch: "+std::to_string(actual));
 // MAME loads this device ROM with ROM_LOAD16_WORD_SWAP: exchange bytes in each 16-bit word.
 Bytes rom=raw;for(size_t i=0;i<rom.size();i+=2)std::swap(rom[i],rom[i+1]);
 auto be32=[&](size_t o){return (uint32_t(rom[o])<<24)|(uint32_t(rom[o+1])<<16)|(uint32_t(rom[o+2])<<8)|rom[o+3];};
 std::cout<<"H8 ROM CRC32 F8C459F2 OK; MAME 16-bit word swap applied\n";
 std::cout<<"Reset vector [000000] = "<<std::hex<<std::setw(6)<<std::setfill('0')<<be32(0)<<"\n";
 std::cout<<"Vector table (first 64 entries):\n";
 for(unsigned i=0;i<64;i++){uint32_t v=be32(i*4);std::cout<<std::setw(4)<<i*4<<" : "<<std::setw(8)<<v<<((v<rom.size()&&(v&1)==0)?" *":"")<<"\n";}
 std::cout<<"Reset entry bytes at 0x100 (word-swapped):\n";
 for(unsigned i=0;i<0x40;i+=2)std::cout<<std::setw(4)<<0x100+i<<" : "<<std::setw(4)<<((uint16_t(rom[0x100+i])<<8)|rom[0x101+i])<<"\n";
 std::cout<<"NOTE: this is ROM validation/vector inspection only; H8 execution and JVS input protocol are not yet emulated.\n";return 0;
}
int main(int argc,char**argv){try{
#ifdef _WIN32
if(argc==2&&std::string(argv[1])=="--d3d11-probe")return d3dProbe();
#endif
if(argc==3 && std::string(argv[1])=="--h8-inspect")return inspectH8Rom(argv[2]);
if(argc==2 && std::string(argv[1])=="--selftest"){auto b=merge({0x78,0x34},{0x56,0x12});if(!partialStoreTest()||!colorTest()||!gteMemoryTest()||!vectorTest()||!geometryTest()||!videoTest()||!dicrTest()||!rasterTest()||!lineTest()||!textureTest()||!irqTest()||!otcListTest()||!gpuDmaTest()||!bankTest()||!mcuTest()||!gunTest()||!gpuTest()||!mdecTest()||!gteTest()||!exceptionTest()||!sharedTest()||word(b,0)!=0x12345678||crc({'1','2','3','4','5','6','7','8','9'})!=0xcbf43926)return 1;std::cout<<"PASS\n";return 0;}
bool probe=false,live=false,captures=true,turbo=false;uint64_t budget=2000000000ULL;for(int i=2;i<argc;i++){std::string arg=argv[i];if(arg=="--probe-stress-exit")probe=true;else if(arg=="--window")live=true;else if(arg=="--turbo")turbo=true;else if(arg=="--raw-display")rawDisplay=true;else if(arg=="--input-trace")inputTrace=true;else if(arg=="--renderer"&&i+1<argc){std::string mode=argv[++i];if(mode=="d3d11")hardwareRenderer=true;else if(mode=="software")hardwareRenderer=false;else throw std::runtime_error("Unknown renderer");}else if(arg=="--no-captures")captures=false;else if(arg=="--budget"&&i+1<argc){std::string s=argv[++i];if(s.empty()||s.find_first_not_of("0123456789")!=std::string::npos)throw std::runtime_error("Invalid budget");budget=std::stoull(s);if(!budget)throw std::runtime_error("Invalid budget");}else throw std::runtime_error("Unknown option "+arg);}
if(argc<2){std::cerr<<"Usage: System12Recomp <extracted ROM directory>\n";return 2;}
std::filesystem::path p=argv[1];auto a=load(p/"ob2vera.2e"),b=load(p/"ob2vera.2j");
if(a.size()!=2097152||b.size()!=2097152||crc(a)!=0x77162ae0||crc(b)!=0x628f0830)throw std::runtime_error("Unexpected program ROM revision");
auto image=merge(a,b);std::cout<<"ROM CRC OK; candidate byte-interleaved image: "<<image.size()<<" bytes\n";
for(size_t i=0;i<128;i+=4){auto w=word(image,i);std::cout<<std::hex<<std::setw(8)<<std::setfill('0')<<i<<" "<<std::setw(8)<<w<<" opcode="<<(w>>26)<<"\n";}
auto dl=load(p/"ob1rom0l.ic12"),du=load(p/"ob1rom0u.ic11");if(dl.size()!=0x400000||du.size()!=0x400000||crc(dl)!=0xf8b6a599u||crc(du)!=0x0625db92u)throw std::runtime_error("Unexpected data ROM revision");auto data=merge(dl,du);std::cout<<"DATA ROM CRC OK; four 2 MiB banks\n";boot(image,data,probe,live,budget,captures,turbo);return 0;
}catch(const std::exception&e){std::cerr<<e.what()<<"\n";return 1;}}
