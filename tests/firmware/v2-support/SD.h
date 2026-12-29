#pragma once
// In-memory filesystem with injected write failures, for the actual Storage class.
#include <cstdint>
#include <cstring>
#include <algorithm>
#include <map>
#include <memory>
#include <string>
#include <vector>
constexpr int FILE_READ=0,FILE_WRITE=1;
#ifndef AM1_TEST_EXTERNAL_CLOCK
inline uint32_t millis(){return 10;}
inline void delay(int){}
#endif
struct FakeFileData {std::vector<uint8_t> bytes;};
inline uint64_t readOperations=0,writeOperations=0;
inline int64_t writeBudget=-1;
// A test can retain every possible disk image at a mutation boundary.
inline void (*afterMutation)()=nullptr;
inline void mutated(){if(afterMutation)afterMutation();}
class File {
  std::shared_ptr<FakeFileData> node;size_t pos=0;bool writable=false;
public:
  std::string directory,last;
  std::string getNextFileName();
  File()=default;
  File(std::shared_ptr<FakeFileData> n,bool w):node(n),writable(w){}
  explicit operator bool() const{return bool(node);}
  size_t size() const{return node?node->bytes.size():0;}
  bool seek(size_t at){if(!node || at>node->bytes.size())return false;pos=at;return true;}
  size_t read(uint8_t* p,size_t n){++readOperations;if(!node)return 0;n=std::min(n,node->bytes.size()-pos);memcpy(p,node->bytes.data()+pos,n);pos+=n;return n;}
  size_t write(const uint8_t* p,size_t n){
    ++writeOperations;
    if(!node || !writable)return 0;
    if(writeBudget>=0){n=std::min(n,size_t(writeBudget));writeBudget-=n;}
    if(pos+n>node->bytes.size())node->bytes.resize(pos+n);memcpy(node->bytes.data()+pos,p,n);pos+=n;mutated();return n;
  }
  void flush(){}void close(){node.reset();}
};
class FakeSD {
public:
  std::map<std::string,std::shared_ptr<FakeFileData>> files;
  std::map<std::string,uint64_t> opens;
  std::string unreadablePath,statFailurePath;
  bool failRename=false,failCreate=false;
  void (*beforeCreate)()=nullptr;
  uint64_t capacity=64*1024*1024;
  unsigned spaceReads=0,stats=0;
  uint64_t totalBytes(){++spaceReads;return capacity;}
  uint64_t usedBytes(){++spaceReads;uint64_t n=0;for(auto& f:files)n+=f.second->bytes.size();return n;}
  bool remove(const char* path){++writeOperations;bool ok=files.erase(path)>0;mutated();return ok;}
  File open(const char* path,int mode){
    ++readOperations;++opens[path];
    auto it=files.find(path);
    if(mode==FILE_READ){
      if(it==files.end() || unreadablePath==path)return {};
      File f(it->second,false);
      f.directory=path;
      return f;
    }
    if(beforeCreate)beforeCreate();
    if(failCreate)return {};
    ++writeOperations;
    auto n=std::make_shared<FakeFileData>();files[path]=n;mutated();return File(n,true);
  }
  File open(const char* path,const char* mode){
    ++readOperations;++opens[path];
    if(!strcmp(mode,"wx")){
      if(beforeCreate)beforeCreate();
      if(failCreate || files.count(path))return {};
      ++writeOperations;
      return File(files[path]=std::make_shared<FakeFileData>(),true);
    }
    auto it=files.find(path);return it==files.end()?File():File(it->second,true);
  }
  bool exists(const char* path){++stats;++readOperations;return files.count(path);}
  bool mkdir(const char* path){++writeOperations;files[path]=std::make_shared<FakeFileData>();return true;}
  bool rename(const char* from,const char* to){++writeOperations;if(failRename || !exists(from) || exists(to))return false;files[to]=files[from];files.erase(from);mutated();return true;}
};
inline FakeSD SD;

inline std::string File::getNextFileName(){
  ++readOperations;
  const auto prefix=directory+"/";
  auto it=SD.files.upper_bound(last.empty()?prefix:last);
  if(it==SD.files.end() || it->first.find(prefix)!=0)return {};
  return last=it->first;
}
