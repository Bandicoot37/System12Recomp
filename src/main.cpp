#include <iostream>
#include <fstream>
#include <vector>
#include <filesystem>
#include <cstdint>
#include <stdexcept>
#include <iomanip>
using Bytes=std::vector<uint8_t>;
Bytes load(const std::filesystem::path& p){std::ifstream f(p,std::ios::binary);if(!f)throw std::runtime_error("Missing "+p.string());return Bytes(std::istreambuf_iterator<char>(f),{});}
uint32_t crc(const Bytes& b){uint32_t c=~0u;for(auto v:b){c^=v;for(int i=0;i<8;i++)c=(c>>1)^((c&1)?0xedb88320u:0);}return ~c;}
Bytes merge(const Bytes&a,const Bytes&b){if(a.size()!=b.size())throw std::runtime_error("Unequal ROM sizes");Bytes out(a.size()*2);for(size_t i=0;i<a.size();i++){out[2*i]=a[i];out[2*i+1]=b[i];}return out;}
uint32_t word(const Bytes& b,size_t i){return uint32_t(b.at(i))|(uint32_t(b.at(i+1))<<8)|(uint32_t(b.at(i+2))<<16)|(uint32_t(b.at(i+3))<<24);}

// Diagnostic interpreter, not a native recompiler. Stop on unknown hardware.
void boot(const Bytes& rom){
 uint32_t regs[32]={},pc=0xbfc00000,next=pc+4;
 for(unsigned step=0;step<100000;step++){
 uint32_t p=pc,phys=p&0x1fffffff;
 if(phys<0x1fc00000||uint64_t(phys)-0x1fc00000+4>rom.size()||(p&3)){std::cout<<"STOP fetch "<<std::hex<<p<<"\n";return;}
 uint32_t w=word(rom,phys-0x1fc00000),op=w>>26,s=(w>>21)&31,t=(w>>16)&31,d=(w>>11)&31,imm=w&65535,si=imm|(imm&0x8000?0xffff0000u:0);
 pc=next;next=pc+4;
 if(step<256)std::cout<<"STEP "<<std::dec<<step<<" PC "<<std::hex<<p<<" OP "<<w<<"\n";
 switch(op){
 case 0: if(w==0)break; if((w&63)==0x21)regs[d]=regs[s]+regs[t];else if((w&63)==0x25)regs[d]=regs[s]|regs[t];else if((w&63)==8)next=regs[s];else {std::cout<<"STOP SPECIAL "<<w<<"\n";return;}break;
 case 2:case 3:if(op==3)regs[31]=p+8;next=((p+4)&0xf0000000)|((w&0x3ffffff)<<2);break;
 case 4:case 5:if((regs[s]==regs[t])==(op==4))next=p+4+(si<<2);break;
 case 9:regs[t]=regs[s]+si;break;
 case 12:regs[t]=regs[s]&imm;break;
 case 13:regs[t]=regs[s]|imm;break;
 case 15:regs[t]=imm<<16;break;
 case 43:{uint32_t a=(regs[s]+si)&0x1fffffff;std::cout<<"WRITE "<<std::hex<<a<<" = "<<regs[t]<<" PC "<<p<<"\n";if(a!=0x1f801010&&a!=0x1f801814){std::cout<<"STOP unmapped write\n";return;}std::cout<<"Observed initialization write (no device side effects)\n";break;}
 default:std::cout<<"STOP unsupported opcode "<<std::hex<<op<<" at "<<p<<"\n";return;
 }regs[0]=0;
 }std::cout<<"STOP budget\n";
}

int main(int argc,char**argv){try{
if(argc==2 && std::string(argv[1])=="--selftest"){auto b=merge({0x78,0x34},{0x56,0x12});if(word(b,0)!=0x12345678||crc({'1','2','3','4','5','6','7','8','9'})!=0xcbf43926)return 1;std::cout<<"PASS\n";return 0;}
if(argc!=2){std::cerr<<"Usage: System12Recomp <extracted ROM directory>\n";return 2;}
std::filesystem::path p=argv[1];auto a=load(p/"ob2vera.2e"),b=load(p/"ob2vera.2j");
if(a.size()!=2097152||b.size()!=2097152||crc(a)!=0x77162ae0||crc(b)!=0x628f0830)throw std::runtime_error("Unexpected program ROM revision");
auto image=merge(a,b);std::cout<<"ROM CRC OK; candidate byte-interleaved image: "<<image.size()<<" bytes\n";
for(size_t i=0;i<128;i+=4){auto w=word(image,i);std::cout<<std::hex<<std::setw(8)<<std::setfill('0')<<i<<" "<<std::setw(8)<<w<<" opcode="<<(w>>26)<<"\n";}
boot(image);return 0;
}catch(const std::exception&e){std::cerr<<e.what()<<"\n";return 1;}}
