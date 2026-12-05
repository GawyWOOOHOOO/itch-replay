#include "replay/book.hpp"
#include "replay/codec.hpp"
#include "replay/snapshot.hpp"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iomanip>
#include <iostream>
#include <span>
#include <string_view>
using namespace replay;
namespace {
using Clock=std::chrono::steady_clock;
size_t number(std::string_view s) {
 size_t v{};auto [p,ec]=std::from_chars(s.data(),s.data()+s.size(),v);
 if(ec!=std::errc{}||p!=s.data()+s.size()||v==0||v>1000000)throw Error("argument must be 1..1000000");return v;
}
struct Result {size_t events{};uint64_t checksum{};double seconds{};std::vector<double> ns;};
Result pass(std::span<const uint8_t> bytes,size_t capacity,bool latency,size_t expected) {
 FastBook book(capacity);Reader reader(bytes);Frame f;Result r;if(latency)r.ns.reserve(expected);
 auto start=Clock::now();
 while(reader.offset()<bytes.size()) {
  auto a=latency?Clock::now():Clock::time_point{};
  if(!reader.next(f))throw Error("unexpected EOF");book.apply(f.event);auto top=book.top(f.event.locate);
  r.checksum=(r.checksum*1099511628211ULL)^top.bid^top.ask^top.bid_shares^top.ask_shares;
  if(latency){auto z=Clock::now();r.ns.push_back(std::chrono::duration<double,std::nano>(z-a).count());}
  ++r.events;
 }
 r.seconds=std::chrono::duration<double>(Clock::now()-start).count();return r;
}
double percentile(const std::vector<double>& sorted,double q) {
 return sorted.at(static_cast<size_t>(std::ceil(q*sorted.size()))-1);
}
}
int main(int argc,char** argv) {
 try {
  if(argc!=4)throw Error("usage: replay_probe FILE PASSES CAPACITY");
  auto passes=number(argv[2]),capacity=number(argv[3]);
  std::ifstream in(argv[1],std::ios::binary|std::ios::ate);if(!in)throw Error("cannot open input");
  auto n=in.tellg();if(n<=0||n>512*1024*1024)throw Error("input must be 1..512 MiB");
  std::vector<uint8_t> bytes(static_cast<size_t>(n));in.seekg(0);
  if(!in.read(reinterpret_cast<char*>(bytes.data()),n))throw Error("input read failed");
  // One complete warmup before any measurements; reset book for every pass.
  auto warm=pass(bytes,capacity,false,0);double seconds=0;
  auto validate=[&](const Result& r){if(r.events!=warm.events||r.checksum!=warm.checksum)throw Error("replay integrity mismatch");};
  for(size_t i=0;i<passes;++i){auto r=pass(bytes,capacity,false,0);validate(r);seconds+=r.seconds;}
  auto latency=pass(bytes,capacity,true,warm.events);validate(latency);
  std::sort(latency.ns.begin(),latency.ns.end());
  std::cout<<std::setprecision(17)<<"{\"input_hash\":"<<input_hash(bytes)<<",\"bytes\":"<<bytes.size()
   <<",\"events_per_pass\":"<<warm.events<<",\"passes\":"<<passes<<",\"checksum\":"<<warm.checksum
   <<",\"seconds\":"<<seconds<<",\"events_per_second\":"<<static_cast<double>(warm.events)*passes/seconds
   <<",\"p50_ns\":"<<percentile(latency.ns,.50)<<",\"p95_ns\":"<<percentile(latency.ns,.95)
   <<",\"p99_ns\":"<<percentile(latency.ns,.99)<<",\"failures\":0}\n";
 }catch(const std::exception& e){std::cerr<<"failures=1 error: "<<e.what()<<'\n';return 1;}
}
