#include "game.hpp"
#include "pose_judge.hpp"
#include <cassert>
#include <cstdio>
int main(){
    GameState s;
    reset_game_locked(s);
    float progress;
    for(int level=0;level<4;++level){
        Skeleton p{};
        for(int i=0;i<2;++i){
            float d=i?1:-1, x=150+25*d;
            p.kp[L_SHO+i]={x,110,1};
            p.kp[L_ELB+i]={x,60,1};
            p.kp[L_WRI+i]={x,10,1};
            if(level==1){
                p.kp[L_ELB+i]={x+50*d,110,1};
                p.kp[L_WRI+i]={x+100*d,110,1};
            }
            p.kp[L_HIP+i]={x,210,1};
            p.kp[L_KNE+i]={x,260,1};
            p.kp[L_ANK+i]={x,310,1};
            if(level==2 && i) p.kp[L_ANK+i].y=285;
            if(level==3){
                p.kp[L_KNE+i]={x+d*50,210,1};
                p.kp[L_ANK+i]={x+d*50,260,1};
            }
        }
        assert(judge_pose(level,p,.35,progress));
        p.kp[level<2?L_WRI:L_ANK].conf=.1;
        assert(!judge_pose(level,p,.35,progress));
        for(int t=0;t<=1500;t+=20){
            int now=level*2000+t;
            observe_locked(s,s,true,1,now);
            assert(advance_locked(s,now)==(t==1500));
        }
        assert(s.led_mask==((2u<<level)-1));
        printf("PASS L%d / 1500 ms / mask %u\n",level+1,s.led_mask);
    }
    assert(s.phase==PHASE_CLEARED);
    GameState old=s;
    reset_game_locked(s);
    old.level=0;
    observe_locked(s,old,true,1,0);
    assert(!s.pose_ok && !s.led_mask && !s.passed);
    for(int t=0;t<=1400;t+=200)observe_locked(s,s,true,1,t);
    assert(!advance_locked(s,1500));
    assert(!advance_locked(s,1801)&&!s.hold_ms);
    observe_locked(s,s,true,1,2000);
    observe_locked(s,s,false,0,2001);
    observe_locked(s,s,true,1,2002);
    assert(s.since==2002);
    puts("PASS reset / stale inference / camera stall / interrupted hold");
}
