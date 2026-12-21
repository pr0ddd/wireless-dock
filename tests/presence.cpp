#include "../windows-client/presence.hpp"
int main(){
    wd::Presence p;
    if(!p.seen(10) || p.seen(3100) || p.seen(6000)) return 1;
    if(p.expire(25000) || !p.nearby || p.seen(25100)) return 2;
    if(!p.expire(45101) || p.nearby || !p.seen(45200)) return 3;
    if(p.seen(46000) || p.expire(47500)) return 4;
    return 0;
}
