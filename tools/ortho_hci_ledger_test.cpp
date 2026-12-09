// SPDX-License-Identifier: MIT
// Standalone host test of the imported Portall ledger, without ESPHome stubs.
#include "hci_ledger.h"
#include <cassert>
#include <cstdio>
#include <vector>
#include <cstdint>
using esphome::portall_bt::HciLedger;
using Bytes=std::vector<uint8_t>;
using Events=std::vector<Bytes>;
static void emit(const uint8_t *p,uint16_t n,void *arg){
    static_cast<Events*>(arg)->emplace_back(p,p+n);
}
int main(){
    HciLedger l;
    Events events;
    const uint8_t reset[]={0x03,0x0c,0};
    const uint8_t complete[]={0x0e,4,1,0x03,0x0c,0};
    l.note_sent(reset,sizeof(reset),10);
    assert(l.waiting()==1);
    l.note_received(complete,sizeof(complete));
    assert(l.waiting()==0);
    const uint8_t inquiry[]={0x01,0x04,5,0x33,0x8b,0x9e,10,0};
    const uint8_t status[]={0x0f,4,0,1,0x01,0x04};
    l.note_sent(inquiry,sizeof(inquiry),20);
    l.note_received(status,sizeof(status));
    assert(l.waiting()==0 && l.pending()==1);
    const uint8_t connection[]={0x03,11,0,0x42,0,1,2,3,4,5,6,1,0};
    l.note_received(connection,sizeof(connection));
    assert(l.links()==1);
    const uint8_t read_version[]={0x01,0x10,0};
    l.note_sent(read_version,sizeof(read_version),30);
    assert(l.waiting()==1);
    assert(l.lost(emit,&events)==3);
    assert(events.size()==3);
    assert(events[0][0]==0x0e && events[0][3]==1 && events[0][4]==0x10 && events[0][5]==0x0c);
    assert((events[1]==Bytes{0x01,1,0}));
    assert((events[2]==Bytes{0x05,4,0,0x42,0,8}));
    assert(l.links()==0 && l.pending()==0 && l.waiting()==0);
    assert(l.lost(emit,&events)==0);
    std::puts("Portall ledger standalone: command credit, inquiry, ACL link loss PASS");
}
