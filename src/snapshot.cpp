#include "replay/snapshot.hpp"
#include <fstream>
#include <iterator>
#include <limits>
namespace replay {
uint64_t input_hash(std::span<const uint8_t> bytes) {
 uint64_t h=14695981039346656037ULL;
 for(auto b:bytes) { h^=b; h*=1099511628211ULL; }
 return h;
}
namespace {
constexpr size_t max_bytes=64*1024*1024;
void put(std::vector<uint8_t>& b,uint64_t v,size_t n) {
 for(size_t i=n;i>0;--i) b.push_back(static_cast<uint8_t>(v>>((i-1)*8)));
}
struct Cursor {
 std::span<const uint8_t> b; size_t p{};
 uint64_t get(size_t n) {
  if(n>b.size()-p) throw Error("truncated snapshot");
  uint64_t v=0; for(size_t i=0;i<n;++i) v=(v<<8)|b[p++]; return v;
 }
};
}
void save_snapshot(const std::filesystem::path& path,const Snapshot& s) {
 if(s.offset>s.input_size || s.orders.size()>(max_bytes-52)/31) throw Error("snapshot bounds");
 std::vector<uint8_t> b{'I','T','C','H','S','N','A','P'};
 put(b,1,4); put(b,s.offset,8); put(b,s.input_size,8); put(b,s.input_hash,8); put(b,s.orders.size(),8);
 uint64_t last=0; bool first=true;
 for(const auto& o:s.orders) {
  if((!first&&o.id<=last)||!o.shares||(o.side!='B'&&o.side!='S')||o.price>2000000000U) throw Error("invalid snapshot order");
  first=false;last=o.id;
  put(b,o.id,8);put(b,o.locate,2);put(b,static_cast<uint8_t>(o.side),1);put(b,o.shares,4);put(b,o.price,4);
  for(char c:o.stock) put(b,static_cast<uint8_t>(c),1);
  for(char c:o.mpid) put(b,static_cast<uint8_t>(c),1);
 }
 put(b,input_hash(b),8);
 std::ofstream out(path,std::ios::binary|std::ios::trunc);
 if(!out || !out.write(reinterpret_cast<const char*>(b.data()),static_cast<std::streamsize>(b.size()))) throw Error("cannot write snapshot");
 out.close(); if(!out) throw Error("cannot close snapshot");
}
Snapshot load_snapshot(const std::filesystem::path& path) {
 std::ifstream in(path,std::ios::binary|std::ios::ate);
 if(!in) throw Error("cannot open snapshot");
 auto n=in.tellg(); if(n<52||n>static_cast<std::streamoff>(max_bytes)) throw Error("snapshot size bounds");
 std::vector<uint8_t> b(static_cast<size_t>(n));in.seekg(0);
 if(!in.read(reinterpret_cast<char*>(b.data()),n)) throw Error("cannot read snapshot");
 Cursor c{b}; for(char x:std::string("ITCHSNAP")) if(c.get(1)!=static_cast<uint8_t>(x)) throw Error("snapshot magic");
 if(c.get(4)!=1) throw Error("snapshot version");
 Snapshot s;s.offset=c.get(8);s.input_size=c.get(8);s.input_hash=c.get(8);auto count=c.get(8);
 if(s.offset>s.input_size||count>(max_bytes-52)/31||b.size()!=52+count*31) throw Error("snapshot bounds");
 Cursor tail{std::span<const uint8_t>(b).last(8)};
 if(input_hash(std::span<const uint8_t>(b).first(b.size()-8))!=tail.get(8)) throw Error("snapshot checksum");
 s.orders.reserve(static_cast<size_t>(count));
 for(uint64_t i=0;i<count;++i) {
  Order o;o.id=c.get(8);o.locate=static_cast<uint16_t>(c.get(2));o.side=static_cast<char>(c.get(1));o.shares=static_cast<uint32_t>(c.get(4));o.price=static_cast<uint32_t>(c.get(4));
  for(auto& x:o.stock)x=static_cast<char>(c.get(1));for(auto& x:o.mpid)x=static_cast<char>(c.get(1));
  if((!s.orders.empty()&&o.id<=s.orders.back().id)||!o.shares||(o.side!='B'&&o.side!='S')||o.price>2000000000U) throw Error("invalid snapshot order");
  s.orders.push_back(o);
 }
 return s;
}
}
