// Exercise the production recorder with a private temporary output path.
#define _CRT_SECURE_NO_WARNINGS
#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
struct real_point3d { float x,y,z; };
struct real_vector3d { float i,j,k; };
static int g_record_epoch=1, g_record_number=1;
static unsigned presses;
static unsigned port_input_function_presses(int) { return presses; }
static void bot_play_log_write(const char*) {}
static const char *output;
#define PORT_STORAGE_PATH 1024
#define csnzprintf snprintf
static bool port_storage_data_file(const char*,char *path) {
    return snprintf(path,PORT_STORAGE_PATH,"%s",output)<PORT_STORAGE_PATH;
}
#include "../../sdk/online/mp_bots_recorder.inl"

int main(int argc,char **argv) {
    assert(argc==2);
    output=argv[1];
    record_poll(0);
    ++presses;
    record_poll(100);
    record_poll(101);
    assert(g_record_mark==1 && g_record_mark_tick==100);
    auto &h=g_record_history[0];
    auto &f=g_record_current[0];
    f.epoch=1; f.unit=33; f.map=380; f.engine=3; f.layout=(int)0xdb6f68c5u;
    f.route[0]=709; f.route[1]=31; f.length=2; f.cursor=1;
    f.from=709; f.step=31;
    f.human=-1; f.forward=.75f; f.intent=4;
    f.speed_trait=f.gravity_trait=1;
    f.state=65; f.candidate_count=1; f.options[0]={4,7,.25f,7.25f};
    std::vector<int> ticks;
    auto write=[&](const s_record_frame &v) {
        if (!ticks.empty()) assert(ticks.back()<v.tick);
        ticks.push_back(v.tick);
        record_write(v);
    };
    for (int i=0;i<=240;i++) {
        f.tick=i; f.bookmark=i==100; f.reasons=0;
        f.pos={-1.33f,25.57f,60.9f}; f.goal={-2.81f,26.44f,60.92f};
        // Synthetic delivery of the Narrows crossing to the real writer.
        f.takeoff={-.92552f,25.15536f,60.53361f};
        f.landing={-1.32552f,25.55537f,60.90002f};
        f.phase=(i>=64 && i<100)?2:0;
        f.eye={1,2,3};
        f.view_yaw=.5f;
        f.contacts[3]={{4,5,6},42,3,0};
        f.kind=f.phase?1:0;
        f.state=64|(i==64?128:0)|(i==100?256:0)|((i<=64 || i>=100)?1:0);
        if (f.phase) {
            float t=(i-64)/36.f;
            f.pos={f.takeoff.x-.4f*t,f.takeoff.y+.4f*t,f.takeoff.z+.36641f*t+4*t*(1-t)};
        }
        if (i==64) record_event(i,0,"crossstart",709,31);
        if (i==120) record_event(i,0,"navstall",709,31);
        record_push(h,f,write);
        record_push(h,f,write);
    }
    assert(ticks.front()==10 && ticks.back()==180 && ticks.size()==171);
    assert(g_record_file && !g_record_stopped);
    fclose(g_record_file);
    g_record_file=nullptr;
    assert(!record_open() && g_record_stopped && !g_record_file);
    FILE *check=fopen(output,"rb");
    assert(check && fseek(check,0,SEEK_END)==0 && ftell(check)==8+171*(long)sizeof(s_record_frame));
    fclose(check);
    ++f.unit;
    f.tick=241;
    f.bookmark=2;
    record_push(h,f,[&](auto &v){assert(v.tick==241);});
    assert(h.count==1);
    f.bookmark=0;
    record_event(241,0,"crossstart",709,31);
    f.tick=242;
    record_push(h,f,[](auto &){});
    f.tick=243; f.state=0;
    record_event(243,0,"crossstart",709,31);
    assert(f.reasons&16);
    ++f.epoch; f.tick=1;
    record_push(h,f,[](auto &v){assert(v.tick==1);});
    assert(h.count==1);
    puts("Recorder checks passed");
}
