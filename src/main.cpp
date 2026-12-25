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
int main(int argc,char**argv){try{
if(argc==2 && std::string(argv[1])=="--selftest"){auto b=merge({0x78,0x34},{0x56,0x12});if(word(b,0)!=0x12345678||crc({'1','2','3','4','5','6','7','8','9'})!=0xcbf43926)return 1;std::cout<<"PASS\n";return 0;}
if(argc!=2){std::cerr<<"Usage: System12Recomp <extracted ROM directory>\n";return 2;}
std::filesystem::path p=argv[1];auto a=load(p/"ob2vera.2e"),b=load(p/"ob2vera.2j");
if(a.size()!=2097152||b.size()!=2097152||crc(a)!=0x77162ae0||crc(b)!=0x628f0830)throw std::runtime_error("Unexpected program ROM revision");
auto image=merge(a,b);std::cout<<"ROM CRC OK; candidate byte-interleaved image: "<<image.size()<<" bytes\n";
for(size_t i=0;i<128;i+=4){auto w=word(image,i);std::cout<<std::hex<<std::setw(8)<<std::setfill('0')<<i<<" "<<std::setw(8)<<w<<" opcode="<<(w>>26)<<"\n";}
std::cout<<"Inspection only; no CPU execution yet.\n";return 0;
}catch(const std::exception&e){std::cerr<<e.what()<<"\n";return 1;}}
