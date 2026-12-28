#pragma once
#include <cassert>
#include <cstdarg>
#include <cstdio>
#include <string>

struct CapturedSerial {
  std::string lines;
  int availableForWrite() const {return 128;}
  void printf(const char* format,...) {
    char buffer[1024]; va_list args;
    va_start(args,format);
    int n=vsnprintf(buffer,sizeof(buffer),format,args);
    va_end(args);
    assert(n>=0 && size_t(n)<sizeof(buffer));
    lines+=buffer;
  }
} Serial;
