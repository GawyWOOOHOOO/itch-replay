#include "replay/book.hpp"
#include "replay/codec.hpp"
#include "replay/snapshot.hpp"
#include "replay/workload.hpp"
#include <algorithm>
#include <charconv>
#include <chrono>
#include <cmath>
#include <fstream>
#include <iostream>
#include <limits>
#include <string_view>
using namespace replay;
namespace {
using Clock=std::chrono::steady_clock;
size_t number(std::string_view text,size_t max=10000000) {
 size_t n{};auto [p,ec]=std::from_chars(text.data(),text.data()+text.size(),n);
 if(ec!=std::errc{}||p!=text.data()+text.size()||n>max)throw Error("invalid numeric argument");return n;
}
std::vector<uint8_t> read_file(const char* path) {
 std::ifstream in(path,std::ios::binary|std::ios::ate);if(!in)throw Error("cannot open input");
 auto n=in.tellg();if(n<0||n>512*1024*1024)throw Error("input exceeds 512 MiB bound");
 std::vector<uint8_t>b(static_cast<size_t>(n));in.seekg(0);
 if(!b.empty()&&!in.read(reinterpret_cast<char*>(b.data()),n))throw Error("cannot read input");return b;
}
void write_file(const char* path,const std::vector<uint8_t>& b) {
 std::ofstream out(path,std::ios::binary);if(!out||!out.write(reinterpret_cast<const char*>(b.data()),static_cast<std::streamsize>(b.size())))throw Error("cannot write input");
}
size_t verify(const std::vector<uint8_t>& b,size_t capacity) {
 ReferenceBook ref(capacity);FastBook fast(capacity);Reader reader(b);Frame f;size_t count=0;
 while(reader.next(f)) {
  ref.apply(f.event);fast.apply(f.event);
  // Full order state catches hidden divergence below best prices; query all symbols in tests.
  if(ref.state()!=fast.state()||ref.top(f.event.locate)!=fast.top(f.event.locate))throw Error("differential mismatch at byte "+std::to_string(f.begin));
  ++count;
 }
 std::cout<<"verified events="<<count<<" failures=0 final_orders="<<fast.size()<<" digest="<<digest(fast.state())<<'\n';return count;
}
struct Measurement {size_t events{};uint64_t checksum{};double seconds{};std::vector<double> ns;};
template<class Book> Measurement run(const std::vector<uint8_t>& bytes,size_t capacity,bool latency,size_t expected) {
 Book book(capacity);Reader reader(bytes);Frame f;Measurement r;if(latency)r.ns.reserve(expected);
 auto start=Clock::now();
 while(reader.offset()<bytes.size()) {
  auto a=latency?Clock::now():Clock::time_point{};
  if(!reader.next(f))throw Error("unexpected EOF");book.apply(f.event);auto t=book.top(f.event.locate);
  r.checksum=(r.checksum*1099511628211ULL)^t.bid^t.ask^t.bid_shares^t.ask_shares;
  if(latency){auto z=Clock::now();r.ns.push_back(std::chrono::duration<double,std::nano>(z-a).count());}
  ++r.events;
 }
 r.seconds=std::chrono::duration<double>(Clock::now()-start).count();return r;
}
double percentile(std::vector<double>& values,double q) {
 std::sort(values.begin(),values.end());return values.at(static_cast<size_t>(std::ceil(q*values.size()))-1);
}
void benchmark(size_t repeats) {
 if(repeats<3)throw Error("benchmark requires at least three repeats");
 std::cout<<"workload,seed,cycles,burst,bytes,events,variant,run,events_per_second,p50_ns,p95_ns,p99_ns,failures,checksum\n";
 for(auto burst:{size_t{64},size_t{2048}}) {
  size_t cycles=burst==64?1000:48;auto b=make_workload(42,cycles,burst);size_t count=0;{Reader rd(b);Frame f;while(rd.next(f))++count;}
  // Identical bytes and validation for each benchmark workload; excluded from timers.
  ReferenceBook ref(burst);FastBook fast(burst);Reader rd(b);Frame f;
  while(rd.next(f)){ref.apply(f.event);fast.apply(f.event);if(ref.top(f.event.locate)!=fast.top(f.event.locate))throw Error("benchmark preflight top mismatch");}
  if(ref.state()!=fast.state())throw Error("benchmark preflight state mismatch");
  auto warm_ref=run<ReferenceBook>(b,burst,false,count);auto warm_fast=run<FastBook>(b,burst,false,count);
  if(warm_ref.checksum!=warm_fast.checksum)throw Error("warmup checksum mismatch");
  for(size_t i=0;i<repeats;++i) {
   // Alternate order to limit systematic temperature/order bias, serialize all passes.
   auto measure=[&](bool optimized){
    auto throughput=optimized?run<FastBook>(b,burst,false,count):run<ReferenceBook>(b,burst,false,count);
    auto latency=optimized?run<FastBook>(b,burst,true,count):run<ReferenceBook>(b,burst,true,count);
    if(throughput.checksum!=warm_ref.checksum||latency.checksum!=warm_ref.checksum||throughput.events!=count||latency.events!=count)throw Error("benchmark integrity failure");
    auto p50=percentile(latency.ns,.50),p95=percentile(latency.ns,.95),p99=percentile(latency.ns,.99);
    std::cout<<"burst,42,"<<cycles<<','<<burst<<','<<b.size()<<','<<count<<','<<(optimized?"fast":"reference")<<','<<i+1<<','<<count/throughput.seconds<<','<<p50<<','<<p95<<','<<p99<<",0,"<<throughput.checksum<<'\n';
   };
   measure(i%2==1);measure(i%2==0);
  }
 }
}
void usage() {std::cerr<<"usage: itch_replay demo | generate FILE [cycles burst seed] | verify FILE [capacity] | replay FILE [capacity] | snapshot FILE SNAP EVENTS [capacity] | resume FILE SNAP [capacity] | benchmark [repeats]\n";}
}
int main(int argc,char** argv) {
 try {
  if(argc<2){usage();return 2;}std::string cmd=argv[1];
  if(cmd=="demo"&&argc==2){auto b=tiny_fixture();verify(b,65536);return 0;}
  if(cmd=="benchmark"&&argc<=3){benchmark(argc==3?number(argv[2],100):5);return 0;}
  if(cmd=="generate"&&(argc==3||argc==6)){
   if(argc==6 && number(argv[3],10000)> (512*1024*1024/200)/std::max(size_t{1},number(argv[4],65536))) throw Error("generated workload exceeds 512 MiB bound");
   auto b=argc==3?tiny_fixture():make_workload(number(argv[5]),number(argv[3],10000),number(argv[4],65536));
   write_file(argv[2],b);std::cout<<"generated synthetic bytes="<<b.size()<<'\n';return 0;
  }
  if(cmd=="verify"&&(argc==3||argc==4)){verify(read_file(argv[2]),argc==4?number(argv[3]):65536);return 0;}
  if(cmd=="replay"&&(argc==3||argc==4)){
   auto b=read_file(argv[2]);auto r=run<FastBook>(b,argc==4?number(argv[3]):65536,false,0);
   std::cout<<"events="<<r.events<<" failures=0 top_checksum="<<r.checksum<<" events_per_second="<<r.events/r.seconds<<'\n';return 0;
  }
  if(cmd=="snapshot"&&(argc==5||argc==6)){
   auto b=read_file(argv[2]);FastBook book(argc==6?number(argv[5]):65536);Reader rd(b);Frame f;size_t count=number(argv[4]);
   for(size_t i=0;i<count;++i){if(!rd.next(f))throw Error("snapshot event count beyond EOF");book.apply(f.event);}
   save_snapshot(argv[3],Snapshot{rd.offset(),b.size(),input_hash(b),book.state()});
   std::cout<<"snapshot offset="<<rd.offset()<<" orders="<<book.size()<<'\n';return 0;
  }
  if(cmd=="resume"&&(argc==4||argc==5)){
   auto b=read_file(argv[2]);auto s=load_snapshot(argv[3]);
   if(s.input_size!=b.size()||s.input_hash!=input_hash(b))throw Error("snapshot input identity mismatch");
   // Validate the offset against framing rather than assuming an arbitrary byte is a boundary.
   Reader boundaries(b);Frame f;while(boundaries.offset()<s.offset)if(!boundaries.next(f))throw Error("offset beyond EOF");
   if(boundaries.offset()!=s.offset)throw Error("snapshot offset is not a frame boundary");
   FastBook book(argc==5?number(argv[4]):65536);book.restore(s.orders);Reader rd(b,static_cast<size_t>(s.offset));size_t count=0;
   while(rd.next(f)){book.apply(f.event);++count;}
   std::cout<<"resumed_events="<<count<<" failures=0 final_orders="<<book.size()<<" digest="<<digest(book.state())<<'\n';return 0;
  }
  usage();return 2;
 } catch(const std::exception& e){std::cerr<<"failures=1 error: "<<e.what()<<'\n';return 1;}
}
