#pragma once
#include <cstdint>
#include <cstring>

// A borrowed slice. Readers validate JSON before exposing protocol fields.
namespace am1app {
struct Slice {
  const char* first = nullptr;
  const char* end = nullptr;
  bool equals(const char* literal) const {
    return first && size_t(end-first) == strlen(literal) && !memcmp(first,literal,end-first);
  }
};

inline bool jsonSpace(char c) { return c==' ' || c=='\r' || c=='\n' || c=='\t'; }
inline bool digit(char c) { return c >= '0' && c <= '9'; }
inline bool unsignedInteger(Slice s, uint64_t limit, uint64_t& out) {
  if (!s.first || s.first == s.end) return false;
  uint64_t value = 0;
  for (auto p=s.first; p!=s.end; ++p) {
    if (!digit(*p)) return false;
    unsigned d=unsigned(*p-'0');
    if (value>limit/10 || (value==limit/10 && d>limit%10)) return false;
    value=value*10+d;
  }
  out = value;
  return true;
}

struct Field { const char* name; Slice value{}; };

class JsonReader {
  const char* p;
  const char* end;
  const char* base;
  // Bound nesting, work per object and task stack, including hostile objects.
  uint16_t keys[96]{};
  unsigned keyCount = 0;
  void whitespace() { while (p < end && jsonSpace(*p)) ++p; }
  bool take(char c) { if (p == end || *p != c) return false; ++p; return true; }
  static int hex(char c) {
    if (digit(c)) return c-'0';
    if (c>='a' && c<='f') return c-'a'+10;
    if (c>='A' && c<='F') return c-'A'+10;
    return -1;
  }
  bool readHexQuad(unsigned& u) {
    u=0;
    for (int i=0;i<4;i++) {
      if (p==end || hex(*p)<0) return false;
      u = u*16 + hex(*p++);
    }
    return true;
  }
  // Return one Unicode scalar, checking escapes, surrogate pairs and UTF-8.
  bool character(unsigned& u) {
    if (p==end) return false;
    u=uint8_t(*p++);
    if (u=='\\') {
      if (p==end) return false;
      char c=*p++;
      const char* escapes="\"\\/bfnrt";
      const char* values="\"\\/\b\f\n\r\t";
      const char* match=strchr(escapes,c);
      if (c && match) { u=values[match-escapes]; return true; }
      if (c!='u' || !readHexQuad(u) || (u>=0xdc00 && u<=0xdfff)) return false;
      if (u>=0xd800 && u<=0xdbff) {
        unsigned low;
        if (!take('\\') || !take('u') || !readHexQuad(low) || low<0xdc00 || low>0xdfff) return false;
        u=0x10000 + ((u-0xd800)<<10) + low-0xdc00;
      }
      return true;
    }
    if (u<128) return u>=32 && u!='"';
    unsigned count = u<0xe0 ? 1 : u<0xf0 ? 2 : 3;
    if (u<0xc2 || u>0xf4) return false;
    u &= 0x7f >> (count+1);
    for (unsigned i=0;i<count;i++) {
      if (p==end || (uint8_t(*p)&0xc0)!=0x80) return false;
      u=(u<<6) | (uint8_t(*p++)&63);
    }
    return u >= (count==1 ? 128u : count==2 ? 2048u : 65536u)
        && u<=0x10ffff && !(u>=0xd800 && u<=0xdfff);
  }
  bool string() {
    if (!take('"')) return false;
    while (!take('"')) { unsigned u; if (!character(u)) return false; }
    return true;
  }
  bool sameKey(const char* left,const char* right) {
    auto resume=p;
    ++left; ++right;
    bool equal=true;
    while (*left!='"' && *right!='"') {
      unsigned a,b;
      p=left; character(a); left=p;
      p=right; character(b); right=p;
      if (a!=b) { equal=false; break; }
    }
    p=resume;
    return equal && *left=='"' && *right=='"';
  }
  bool literal(const char* word) {
    size_t n=strlen(word);
    if (size_t(end-p)<n || memcmp(p,word,n)) return false;
    p+=n; return true;
  }
  bool number() {
    take('-');
    if (!take('0')) {
      if (p==end || !digit(*p)) return false;
      while (p<end && digit(*p)) ++p;
    }
    if (take('.')) {
      if (p==end || !digit(*p)) return false;
      while (p<end && digit(*p)) ++p;
    }
    if (take('E') || take('e')) {
      if (!take('-')) take('+');
      if (p==end || !digit(*p)) return false;
      while (p<end && digit(*p)) ++p;
    }
    return true;
  }
  bool object(unsigned depth, Field* fields, size_t count, bool strict=false) {
    unsigned start=keyCount;
    whitespace();
    if (take('}')) return true;
    do {
      whitespace();
      const char* key=p;
      if (keyCount==96 || !string()) return false;
      for (unsigned i=start;i<keyCount;i++) if (sameKey(base+keys[i],key)) return false;
      keys[keyCount++]=uint16_t(key-base);
      Slice name{key,p};
      whitespace();
      if (!take(':')) return false;
      whitespace();
      const char* first=p;
      if (!value(depth+1)) return false;
      if (count) {
        char label[64];
        bool known=false;
        if (ascii(name,label,sizeof(label))) {
          for (size_t i=0;i<count;i++) {
            if (strcmp(label,fields[i].name)) continue;
            fields[i].value={first,p};
            known=true;
          }
        }
        if (strict && !known) return false;
      }
      whitespace();
    } while (take(','));
    keyCount=start;
    return take('}');
  }
  bool value(unsigned depth) {
    if (depth>12 || p==end) return false;
    if (take('{')) return object(depth,nullptr,0);
    if (take('[')) {
      whitespace();
      if (take(']')) return true;
      do { whitespace(); if (!value(depth+1)) return false; whitespace(); } while (take(','));
      return take(']');
    }
    if (*p=='"') return string();
    if (*p=='n') return literal("null");
    if (*p=='t') return literal("true");
    if (*p=='f') return literal("false");
    return number();
  }
public:
  explicit JsonReader(Slice s): p(s.first),end(s.end),base(s.first) {}
  template<class Visit> bool forEachArrayElement(Visit visit) {
    if (!p || size_t(end-p)>UINT16_MAX) return false;
    whitespace();
    if (!take('[')) return false;
    whitespace();
    if (!take(']')) {
      do {
        whitespace();
        const char* first=p;
        if (!value(1) || !visit(Slice{first,p})) return false;
        whitespace();
      } while (take(','));
      if (!take(']')) return false;
    }
    whitespace();
    return p==end;
  }
  // Decode a validated string into bounded UTF-8. Keep the byte length so
  // JSON escapes (including U+0000) need no C-string assumptions.
  enum class TextResult { Ok, Invalid, TooLong };
  static TextResult utf8(Slice s,char* dest,size_t capacity,uint8_t& length) {
    JsonReader reader(s);
    if (!s.first || !reader.take('"')) return TextResult::Invalid;
    size_t n=0;
    while (!reader.take('"')) {
      unsigned scalar;
      if (!reader.character(scalar)) return TextResult::Invalid;
      unsigned bytes=scalar<0x80 ? 1 : scalar<0x800 ? 2 : scalar<0x10000 ? 3 : 4;
      if (n+bytes>=capacity || n+bytes>UINT8_MAX) return TextResult::TooLong;
      if (bytes==1) dest[n]=char(scalar);
      else {
        for (unsigned i=bytes-1;i>0;--i) {
          dest[n+i]=char(0x80|(scalar&63));
          scalar>>=6;
        }
        dest[n]=char((bytes==2 ? 0xc0 : bytes==3 ? 0xe0 : 0xf0)|scalar);
      }
      n+=bytes;
    }
    if (reader.p!=reader.end) return TextResult::Invalid;
    dest[n]=0;
    length=uint8_t(n);
    return TextResult::Ok;
  }
  template<size_t N> bool fields(Field (&wanted)[N],bool strict=false) {
    if (!p || size_t(end-p)>UINT16_MAX) return false;
    whitespace();
    if (!take('{') || !object(0,wanted,N,strict)) return false;
    whitespace(); return p==end;
  }
  static bool ascii(Slice s,char* dest,size_t cap,bool allowLineFeeds=false) {
    if (!s.first || !cap) return false;
    JsonReader reader(s);
    if (!reader.take('"')) return false;
    size_t n=0;
    while (!reader.take('"')) {
      unsigned u;
      if (!reader.character(u) || (u<32 && !(allowLineFeeds && u==10)) || u>126 || n+1>=cap) return false;
      dest[n++]=char(u);
    }
    dest[n]=0;
    return reader.p==reader.end;
  }
};
}
