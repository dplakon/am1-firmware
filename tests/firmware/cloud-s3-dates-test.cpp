#include "../../Storage.h"
#include <cassert>
#include <iostream>
int main(){
 Storage store;am1::Experience d;assert(store.begin(d));
 am1::Message m={100,0,1000,true,true,0,true};am1store::pathFor(100,m.path,sizeof(m.path));d.nextId=101;assert(d.append(m));assert(store.save(d));
 assert(!store.stamp((*d.historyAt(0,0)),0));assert(!(*d.historyAt(0,0)).eventTime);
 assert(store.stamp((*d.historyAt(0,0)),1796000000u));assert(store.stamp((*d.historyAt(0,0)),1796000100u));assert((*d.historyAt(0,0)).eventTime==1796000000u);
 Storage reopened;am1::Experience restored;assert(reopened.begin(restored));assert((*restored.historyAt(0,0)).eventTime==1796000000u);
 char name[80];snprintf(name,sizeof(name),"%s.date",m.path);SD.files[name]->bytes[8]^=1;assert(!store.readDate(m.path));
 Storage corrupt;assert(corrupt.begin(restored));assert(!(*restored.historyAt(0,0)).eventTime && restored.count==1);
 writeBudget=2;assert(!store.stamp((*restored.historyAt(0,0)),1796000000u));assert(!(*restored.historyAt(0,0)).eventTime);
 std::cout<<"Dates: persistence, stable retries, unknown clock, corrupt metadata and short writes passed\n";
}
