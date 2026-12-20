#include "Vfrontend_port_tb.h"
#include "verilated.h"
#include <iostream>
int main(int argc,char**argv) {
    Verilated::commandArgs(argc,argv);
    Vfrontend_port_tb rtl;
    unsigned bpc,convert,r,g,b,p3;
    while(std::cin>>bpc>>convert>>r>>g>>b>>p3) {
        rtl.bpc=bpc;rtl.convert=convert;rtl.r=r;rtl.g=g;rtl.b=b;rtl.p3=p3;
        rtl.eval();
        std::cout<<rtl.y<<' '<<rtl.u<<' '<<rtl.v<<' '<<rtl.lane3<<'\n';
    }
    rtl.final();return std::cin.eof()?0:3;
}
