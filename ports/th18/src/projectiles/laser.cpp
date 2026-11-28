#include "projectiles/laser.h"

#include <algorithm>
#include <bit>
#include "dev/compare.h"
#include "stage/ecl_vm.h"
#include <cmath>
#include <cstring>
#include <vector>

#include "core/rng.h"
#include "core/x87.h"
#include "platform/gfx.h"
#ifdef __EMSCRIPTEN__
#include "platform/web_presentation.h"
#endif
#include "player/player.h"
#include "presentation/anm.h"
#include "presentation/msg.h"
#include "presentation/sound.h"
#include "projectiles/bullet_types.h"
#include "stage/enemy.h"
#include "stage/session.h"
#include "stage/stage.h"

namespace laser {
static bool segment_intersection(float ax,float ay,float bx,float by,
                                 float cx,float cy,float dx,float dy,float& x,float& y);
namespace {
constexpr float pi=3.14159265358979323846f;
struct Path {
    Path* next;Path* prev;
    float start,end;int type;float direction[3],pos[3],angle,speed,accel,angle_step;
};
struct CurveNode {float x,y,z,cached[3],angle,length;};
struct CurveVertex{float x,y,z,rhw;uint32_t color;float u,v;};
// ECL713's existing port layout; the native label/color/offset/count/flags
// occupy +28/+2c/+30/+34/+38 instead of +38/+28/+2c/+30/+34.
struct BeamArgs {
    float origin[3],position_step[3],angle,angle_step,length,width;
    int32_t color;float offset;int32_t count;uint32_t flags;int32_t label;
    Extra extras[24];
};
struct BeamData {
    BeamArgs args;
    // Beam never binds, updates or queues this VM. Keep its native layout:
    // AnmVm's port ownership fields reuse the native intrusive-node offsets.
    uint32_t vm[0x60c/4];
    int32_t length_cursor;
    float lengths[512];
};
struct Laser : Object {
    Type kind;
    union {LineArgs line;InfiniteArgs infinite;CurveArgs curve;};
    AnmVm* body;AnmVm* start;AnmVm* tip;
    uint32_t effects;Extra effect[32];float effect_time[32];
    float accel_x,accel_y,turn_angle,turn_speed,reflection_speed;int turn_count;
    int cursor,jump_count,type,color;
    float outside,delay,immune,age;
    std::vector<CurveNode> nodes;
    std::vector<CurveVertex> vertices;
    BeamData* beam;
    Path path;
};

float wrap(float a) {
    int count=0;
    while(a>pi){a-=2*pi;if(count++>32)break;}
    while(a<-pi){a+=2*pi;if(count++>32)break;}
    return a;
}
float aim(float x,float y){const float dx=g_player->x-x,dy=g_player->y-y;return dx==0 && dy==0?pi*0.5f:std::atan2(dy,dx);}
void position_vm(AnmVm* vm,float x,float y,float z=0){vm->pos_x=x;vm->pos_y=y;vm->pos_z=z;}
AnmVm* new_vm(Laser* l,int callback) {
    auto* vm=anm_vm_alloc_raw(static_cast<AnmResource*>(manager->bullet_anm));
    vm->sprite_callback=callback;
    if(callback!=0)vm->callback_object=l;
    return vm;
}
void init_beam(Laser& l,const void* args) {
    auto& beam=*(l.beam=new BeamData{});
    std::memcpy(&beam.args,args,sizeof(beam.args));
    const auto& a=beam.args;
    // 4527ee..45288c: offset and input width are not applied to the live axis.
    l.x=a.origin[0];l.y=a.origin[1];l.z=a.origin[2];
    l.angle=a.angle;l.length=a.length;l.color=a.color;
    l.state=l.field14=3;l.label=a.label;l.width=1;
    for(float& length:beam.lengths)length=l.length;
    beam.length_cursor=0;

    // 452892..452b54: preserve the caller fields across the embedded VM reset.
    auto* vm=beam.vm;
    const uint32_t x=vm[0x5f0/4],y=vm[0x5f4/4],z=vm[0x5f8/4];
    const uint32_t layer=vm[0x18/4],mask=vm[0x548/4];
    std::memset(vm,0,sizeof(beam.vm));
    vm[0x5f0/4]=x;vm[0x5f4/4]=y;vm[0x5f8/4]=z;
    vm[0x18/4]=layer;vm[0x548/4]=mask;
    vm[0x534/4]=7;
    vm[0x538/4]=(vm[0x538/4]&~0x20000u)|0x10000;
    for(int offset:{0x54,0x58,0x5c,0x60,0x6c,0x70,
                   0x3d4,0x3e8,0x3fc,0x410,0x4d8})vm[offset/4]=0x3f800000;
    vm[0x524/4]=0xffffffff;
    vm[0x54c/4]=vm[0x560/4]=uint32_t(-999999);
    vm[0x4dc/4]=0x40490fdb;vm[0x4e0/4]=0x10000;
    for(int offset:{0x574,0x584,0x594,0x5a4})
        vm[offset/4]=uint32_t(reinterpret_cast<uintptr_t>(vm));
    vm[0x534/4]=(vm[0x534/4]&~0x1e0u)|0x20;
}
void free_laser(Laser* l) {
    anm_vm_free(l->body);anm_vm_free(l->start);anm_vm_free(l->tip);
    // 448e90 -> 41b6f0: the embedded Beam VM has no script buffer or children.
    delete l->beam;
    for(Path* p=l->path.next;p;){Path* next=p->next;delete p;p=next;}
    delete l;
}
Extra* extras(Laser& l) {
    if(l.kind==Type::Line)return l.line.extras;
    if(l.kind==Type::Infinite)return l.infinite.extras;
    return l.curve.extras;
}
int transform_se(const Laser& l){return l.kind==Type::Line?l.line.transform_se:l.kind==Type::Infinite?l.infinite.transform_se:l.curve.transform_se;}
void transform_sound(const Laser& l){const int se=transform_se(l);if(se>=0)sound_play_se(se);}
void fire_extra(Laser& l,const Extra& x);

// 452c90 keeps both trig results in x87 until after the radius multiplication.
// Shared by Line/Curve motion construction and the axis cancellation callbacks.
void polar(float angle,float radius,float* destination) {
    x87_polar(angle,radius,destination);
}

void line_extras(Laser& l) {
    const float timer_step=stage::g_speed_scale>0.99f && stage::g_speed_scale<1.01f?1.0f:stage::g_speed_scale;
    bool completed;
    do {
        completed=false;
        while(l.cursor<24) {
            Extra& source=extras(l)[l.cursor];const Extra x=source;
            if(x.type==0 || (x.async==0 && l.effects!=0))break;
            const int record=l.cursor++;
            int bit=0;while((x.type&(1u<<bit))==0)++bit;
            l.effect[bit]=x;l.effect_time[bit]=0;
            switch(x.type) {
            case 1:l.effects|=1;break;
            case 4: {
                const float angle=x.f[1]<=-990?l.angle:x.f[1]>=990?aim(l.x,l.y):x.f[1];
                polar(angle,x.f[0],&l.accel_x);l.effects|=4;
                if(record!=0)transform_sound(l);break;
            }
            case 8:l.effects|=8;if(record!=0)transform_sound(l);break;
            case 0x10:l.turn_angle=x.f[0];l.turn_speed=x.f[1]<=-999?l.speed:x.f[1];l.turn_count=0;l.effects|=0x10;break;
            case 0x40: {
                if(x.i[0]>0) {
                    --source.i[0];l.effects|=0x40;l.reflection_speed=x.f[0]<0?l.speed:x.f[0];
                }break;
            }
            case 0x80:l.immune=float(x.i[0]);break;
            case 0x100:l.outside=float(x.i[0]);break;
            case 0x200:
                // 4494f0: template copy clears the body VM's root/parent.
                anm_vm_bind_script(l.body,static_cast<AnmResource*>(manager->bullet_anm),kBulletTypes[x.i[0]].script+x.i[1]);
                anm_vm_update_self(l.body);break;
            case 0x400:l.state=3;break;
            case 0x800:sound_play_se_at(x.i[0],l.x);break;
            case 0x1000:l.effects|=0x1000;break;
            case 0x2000:fire_extra(l,x);break;
            case 0x8000:l.label=x.i[0];break;
            case 0x10000:
                // 4494f0: the first encounter jumps even when the count is one.
                if(x.i[1]>0) {
                    if(l.jump_count==0)l.jump_count=x.i[1];
                    else if(l.jump_count==1){l.jump_count=0;break;}
                    else --l.jump_count;
                }
                l.cursor=x.i[0];
                break;
            case 0x100000:l.body->flags2=(l.body->flags2&~0x1e0u)|(x.i[0]==0?0:0x20);break;
            case 0x80000000:if(x.i[0]>0){l.effects|=0x80000000u;l.effect_time[31]=float(x.i[0]);}break;
            }
        }
        const bool had_effects=l.effects!=0;
        for(int bit=0;bit<32;++bit) {
            const uint32_t flag=1u<<bit;if((l.effects&flag)==0)continue;
            const Extra& x=l.effect[bit];float& time=l.effect_time[bit];bool end=false;
            if(flag==4) {
                if(time>=x.i[0])end=true;
                else {
                    l.speed+=x.f[0]*stage::g_speed_scale;
                    l.vx+=l.accel_x*stage::g_speed_scale;l.vy+=l.accel_y*stage::g_speed_scale;
                    if(std::fabs(l.vx)>0.0001f || std::fabs(l.vy)>0.0001f)
                        l.angle=float(std::atan2(double(l.vy),double(l.vx)));
                    time+=timer_step;
                }
            } else if(flag==0x10 && x.i[2]==0) {
                // 44a1f0: multiply/divide/subtract in that order; turns keep the raw angle.
                if(time<x.i[0]) {const float v=l.speed-(time*l.speed)/float(x.i[0]);polar(l.angle,v,&l.vx);time+=timer_step;}
                else {transform_sound(l);l.angle+=l.turn_angle;l.speed=l.turn_speed;polar(l.angle,l.speed,&l.vx);time=0;end=++l.turn_count>=x.i[1];if(!end)time+=timer_step;}
            } else if(flag==0x40) {
                float tip[2];polar(l.angle,l.length,tip);
                const float tx=l.x+tip[0],ty=l.y+tip[1];
                const bool edges[]={ty<0 && (x.i[1]&1),ty>448 && (x.i[1]&2),tx<-192 && (x.i[1]&4),tx>192 && (x.i[1]&8)};
                constexpr float boundary[4][4]={{-256,0,256,0},{-256,448,256,448},
                                                {-192,-192,-192,640},{192,-192,192,640}};
                for(int edge=0;edge<4;++edge)if(edges[edge]) {
                    end=true;
                    if(x.i[1]&0x10)continue;
                    const auto& side=boundary[edge];
                    segment_intersection(side[0],side[1],side[2],side[3],tx,ty,l.x,l.y,l.line.pos[0],l.line.pos[1]);
                    l.line.pos[2]=0;l.line.angle=edge<2?-l.angle:wrap(-l.angle-pi);
                    l.line.speed=l.reflection_speed;l.line.offset=0;
                    create_laser(0,&l.line);
                }
            } else if(flag==0x80000000u) {if(int(time)<1)end=true;else time-=timer_step;}
            if(end){l.effects&=~flag;if(flag==0x40)transform_sound(l);completed=true;}
        }
        if(had_effects && l.immune!=0)--l.immune;
    }while(completed);
}

using stage::ecl_border_stack;

int cancel_animation_script(const Laser& l,bool rectangle) {
    if(l.type<18 || l.type==34 || l.type==38)return 209+2*l.color;
    // Line rectangle 44afb4 compares against 30; Infinite rectangle 44d404
    // and the two circle emitters compare against 31.
    if(l.type<=(rectangle && l.kind==Type::Line?30:31))return 257+2*l.color;
    if(l.type<=33)return 281+2*l.color;
    return -1;
}

float integer_stack_word(size_t value) {
    return std::bit_cast<float>(static_cast<uint32_t>(value));
}

// T is the original ESP before 401355. Each caller aligns T - stack_bytes
// down to 16. The direct WinMain scheduler has T eight bytes higher, which
// moves ECL637's aligned frame by 16. Express both layouts against its slots.
int border_cancel_depth(int stack_bytes) {
    if(stack_bytes==0)return 0;
    const bool raster=gfx_raster_wait();
    const int scheduler_remainder=raster?12:4;
    const int aligned=(stack_bytes+15-scheduler_remainder)&~15;
    return aligned+(raster?16:0);
}

int cancel_axis(Laser& l,float x,float y,float a,float b,float angle,int kind,bool rectangle,int respect,int aligned_depth=0) {
    if(respect && l.immune!=0)return 0;
    const bool line=l.kind==Type::Line;
    if(aligned_depth==0x90) {
        auto& words=ecl_border_stack();
        words.far_z=l.z;
        words.near_z=0;
    } else if(aligned_depth==0xa0) {
        // 44be05/44e167 and 44aee7/44d33a clear the fourth sample lane.
        ecl_border_stack().far_z=0;
    }
    if(rectangle && l.length<16)return 0;
    std::vector<bool> hit;
    const float old_x=l.x,old_y=l.y;
    float offset[2];polar(l.angle,8,offset);
    float px=old_x+offset[0],py=old_y+offset[1];
    const float step_x=offset[0]+offset[0],step_y=offset[1]+offset[1];
    float rect_x=0,rect_y=0,rect_step_x=0,rect_step_y=0;
    if(rectangle) {
        // 44aca0/44d0f0 transform the origin once, then advance a second axis
        // in rectangle-local coordinates; they do not retransform world points.
        const float negative_angle=-angle;
        const float sine=float(std::sin(double(negative_angle)));
        const float cosine=float(std::cos(double(negative_angle)));
        const float dx=old_x-x,dy=old_y-y;
        rect_x=cosine*dx-sine*dy;
        rect_y=sine*dx+cosine*dy;
        polar(wrap(l.angle-angle),8,offset);
        rect_x=offset[0]+rect_x;rect_y=offset[1]+rect_y;
        rect_step_x=offset[0]+offset[0];rect_step_y=offset[1]+offset[1];
    }
    const int animation=cancel_animation_script(l,rectangle);
    float last_sample_y=py;
    float step=8;
    for(;rectangle?step+8<=l.length:line?step-8<16*std::floor(l.length/16):step+8<l.length;step+=16) {
        last_sample_y=py;
        const float dx=x-px,dy=y-py;
        const bool inside=rectangle? -a*0.5f<=rect_x && rect_x<=a*0.5f && -b*0.5f<=rect_y && rect_y<=b*0.5f:dx*dx+dy*dy<=a*a;
        hit.push_back(inside);
        if(inside) {
            // 44af8e/44be94/44d3de/44e204 pass a sampled position with Z = 0.
            // Whole-axis cancellation instead carries the laser's own Z.
            if(!line && !rectangle) {
                // 44e050 requests the reward before testing the animation bounds.
                stage::cancel_bullet_point(px,py,0,kind);
                if(px+32>-192 && px-32<192 && py+32>0 && py-32<448) {
                    const uint32_t handle=stage::laser_cancel_animation(px,py,0,animation,false);
                    if(aligned_depth==0xa0 && (l.type<18 || l.type==34 || l.type==38))
                        ecl_border_stack().direction_z=std::bit_cast<float>(handle); // 44e52f
                    if(aligned_depth==0xb0 && (l.type==32 || l.type==33))
                        ecl_border_stack().far_z=std::bit_cast<float>(handle); // 44e32f
                }
            } else {
                const uint32_t handle=stage::laser_cancel_effect(px,py,0,kind,animation,rectangle);
                // 44bfdd / 44b1f5 / 44d645 pass this local to the ANM queue.
                const bool id_in_direction_slot=line && rectangle?
                    l.type>=31 && l.type<=33:l.type>=18 && l.type<=31;
                if(aligned_depth==0x90 && id_in_direction_slot)
                    ecl_border_stack().direction_z=std::bit_cast<float>(handle);
                // 44c06a (Line circle), 44b285/44d6d5 (rectangle).
                if(aligned_depth==0xa0 && (l.type<18 || l.type==34 || l.type==38))
                    ecl_border_stack().near_z=std::bit_cast<float>(handle);
            }
        }
        px+=step_x;py+=step_y;
        if(rectangle){rect_x+=rect_step_x;rect_y+=rect_step_y;}
    }
    // The circle routines write their first sample even for a short axis.
    const size_t count=std::count(hit.begin(),hit.end(),true);
    if(aligned_depth==0x50) {
        auto& words=ecl_border_stack();
        words.direction_z=0;
        if(!line || !hit.empty()) {
            words.far_z=line?py:step;
            words.near_z=integer_stack_word(line?hit.size():count);
        }
    } else if(aligned_depth==0x60) {
        auto& words=ecl_border_stack();
        words.far_z=step_x;
        words.near_z=line?integer_stack_word(count):px;
        words.direction_z=0;
    } else if(aligned_depth==0x70) {
        auto& words=ecl_border_stack();
        words.far_z=line?px:py;
        words.direction_z=old_x;
        if(line && !hit.empty())words.near_z=px;
    } else if(aligned_depth==0x80) {
        auto& words=ecl_border_stack();
        if(line)words.far_z=0;
        words.near_z=old_y;
        words.direction_z=last_sample_y;
    } else if(aligned_depth==0x6f0) {
        // 4359f8 (ECL615/616): the slots overlap the 512-byte hit array.
        auto hit_word=[&](size_t offset) {
            uint32_t bits=0;
            for(size_t i=0;i<4 && offset+i<hit.size();++i)
                bits|=uint32_t(hit[offset+i])<<(8*i);
            return std::bit_cast<float>(bits);
        };
        auto& words=ecl_border_stack();
        words.far_z=hit_word(0x1d4);
        words.near_z=hit_word(0x1e0);
        words.direction_z=hit_word(0x1ec);
    }
    if(count==0)return 0;
    size_t first=0;while(first<hit.size() && hit[first])++first;
    // 44c171/44c18f reuse the scan Y slot as the split cursor on a partial hit.
    if(line && aligned_depth==0x50 && count<hit.size())ecl_border_stack().far_z=integer_stack_word(first);
    if(line && first!=0) {
        if(first==hit.size()){l.flags=(l.flags&~4u)|2;return count;}
        l.x=step_x*float(first)+old_x;l.y=step_y*float(first)+old_y;l.length-=float(first*16);
        if(l.length<=24){l.flags=(l.flags&~4u)|2;return count;}
        l.line.max_length=l.length;l.traveled=float(first*16);
    }
    if(!line)first=0;
    size_t run=first;while(run<hit.size() && !hit[run])++run;
    if(line && aligned_depth==0x50)ecl_border_stack().far_z=integer_stack_word(run);
    if(!line || run<hit.size()) {
        const float retained=float((run-first)*16);
        if(line) {
            l.line.max_length-=l.length-retained;
            if(retained<24)l.flags=(l.flags&~4u)|2;
        }
        l.length=retained;
        for(size_t i=run;i<hit.size();) {
            // 44b411/44c2a3/44d781/44e5b5 advance one hit, then test the
            // outer endpoint. A residual starts only on an unhit sample.
            if(hit[i]){++i;continue;}
            const size_t begin=i;
            do {++i;}while(i<hit.size() && !hit[i]);
            // 44c2e1 saves the Line end index; 44e5f3 saves the Infinite run length.
            if(aligned_depth==0x50)ecl_border_stack().far_z=integer_stack_word(line?i:i-begin);
            if(line && aligned_depth==0xb0) {
                // 44c2ea copies the Line template before testing retained length.
                auto& words=ecl_border_stack();
                words.near_z=l.line.pos[0];
                words.direction_z=l.line.angle;
            }
            if(line && (i-begin)*16<=24)continue;
            LineArgs part{};
            if(line)part=l.line;
            part.pos[0]=float(begin)*step_x+old_x;part.pos[1]=old_y+step_y*float(begin);part.pos[2]=l.z;
            if(line && aligned_depth==0xb0)ecl_border_stack().near_z=part.pos[0]; // 44c357
            if(!line) {
                // 44e624/44e632 write the residual origin before the viewport test.
                if(aligned_depth==0x70)ecl_border_stack().near_z=part.pos[0];
                if(aligned_depth==0x80)ecl_border_stack().far_z=part.pos[1];
            }
            part.max_length=part.start_length=float((i-begin)*16);
            if(!line) {
                part.angle=l.angle;part.end_travel=l.infinite.max_length-float(begin*16);part.width=l.width;part.speed=8;part.type=l.type;part.color=l.color;
                if(rectangle){part.flags=(l.infinite.flags>>1)&1;part.se=part.transform_se=-1;}
            }
            if(line || rectangle || (part.pos[0]+32>-192 && part.pos[0]-32<192 && part.pos[1]+32>0 && part.pos[1]-32<448)) {
                if(!line && aligned_depth==0xb0) {
                    auto& words=ecl_border_stack();
                    words.near_z=part.pos[0]; // 44e705
                    words.direction_z=part.angle; // 44e713
                }
                create_laser(0,&part);
            }
        }
    }
    return count;
}

// 403bc0 intersects the laser axis with a perpendicular through the player.
void graze_axis(float x,float y,float angle) {
    float axis[2],normal[2];
    polar(angle,10.0f,axis);
    polar(wrap(angle+pi*0.5f),10.0f,normal);
    if(std::fabs(axis[0])<0.01f) {
        const float slope=normal[1]/normal[0];
        const float intercept=g_player->y-slope*g_player->x;
        stage::player_graze(x,slope*x+intercept);
    } else {
        const float slope=axis[1]/axis[0];
        const float intercept=y-slope*x;
        if(std::fabs(normal[0])<0.01f) {
            stage::player_graze(g_player->x,slope*g_player->x+intercept);
        } else {
            const float normal_slope=normal[1]/normal[0];
            const float delta=(g_player->y-normal_slope*g_player->x)-intercept;
            const float divisor=slope-normal_slope;
            stage::player_graze(delta/divisor,(delta*slope)/divisor+intercept);
        }
    }
}

void advance_graze_clock(Object& l) {
    l.graze_clock_source=0;
    l.graze_previous=l.graze_current;
    const float speed=stage::g_speed_scale;
    if(speed>0.99f && speed<1.01f){++l.graze_current;l.graze_fraction+=1;}
    else {l.graze_fraction+=speed;l.graze_current=int(l.graze_fraction);}
}

void axis_collision(Laser& l,bool query) {
    if(l.kind==Type::Infinite && l.state!=4 && l.state!=2)return;
    if(l.length<=16 || (l.kind==Type::Line && l.width<=3))return;
    float x=l.x,y=l.y,length=l.length;
    if(l.kind==Type::Infinite)length*=0.9f;
    else if((l.line.flags&2)==0) {
        float offset[2];polar(l.angle,l.length/10.0f,offset);
        x+=offset[0];y+=offset[1];length=(length*4.0f)/5.0f;
    }
    const float width=l.width<32?l.width*0.5f:
        l.kind==Type::Line?l.width-(l.width+16)*0.5f:l.width-(l.width+16)/3;
    const int collision=player_collision_line(x,y,l.angle,length,width,query);
    if(collision==1)cancel_axis(l,g_player->x,g_player->y,32,32,0,0,true,1);
    else if(collision==2) {
        if(l.graze_current%3==0)graze_axis(x,y,l.angle);
        advance_graze_clock(l);
    }
}

void scale_axis_sprite(Laser& laser) {
    AnmVm& body = *laser.body;
    const auto& sprite = anm_manager()->resources[body.anm_table_index]->sprites[body.sprite_id];
    // 44a4f0 / 44cae0: +38 is the atlas width, +34 is the atlas height.
    body.flags2 |= 8u;
    body.scale_x = laser.width / sprite.width;
    body.scale_y = laser.length / sprite.height;
}

bool update_line(Laser& l) {
    line_extras(l);
    if(l.length<l.line.max_length)l.length=std::min(l.length+l.speed*stage::g_speed_scale,l.line.max_length);
    else {
        l.traveled+=l.speed*stage::g_speed_scale;
        l.x+=l.vx*stage::g_speed_scale;l.y+=l.vy*stage::g_speed_scale;l.z+=l.vz*stage::g_speed_scale;
        if(l.line.end_travel>0 && l.traveled+l.length>l.line.end_travel) {
            l.length=l.line.max_length=l.line.end_travel-l.traveled;if(l.length<=0)return true;
        }
    }
    if(int(l.outside)<1 && int(l.delay)<1) {
        float tip[2];polar(l.angle,l.length,tip);
        const auto inside=[&](float x,float y) {
            return x+l.width>-192 && x-l.width<192 && y+l.width>0 && y-l.width<448;
        };
        if(!inside(l.x,l.y) && !inside(l.x+tip[0],l.y+tip[1]))return true;
    }
    const float timer_step=stage::g_speed_scale>0.99f && stage::g_speed_scale<1.01f?1.0f:stage::g_speed_scale;
    if(int(l.outside)>0)l.outside-=timer_step;if(int(l.delay)>0)l.delay-=timer_step;
    axis_collision(l,false);
    scale_axis_sprite(l);
    anm_vm_update_self(l.body);
    if(l.traveled==0)anm_vm_update_self(l.start);
    anm_vm_update_self(l.tip);
    return false;
}

void reset_laser_clock(Object& l) {
    if (!(l.wave_flags&1u)) {l.field24=0;l.wave_flags|=1u;}
    l.wave0=-1;l.wave1=0;l.wave_frac=0;
}

void add_axis_offset(Laser& l,float angle,float distance) {
    if(distance!=0) {
        float offset[2];polar(angle,distance,offset);
        l.x+=offset[0];l.y+=offset[1];
    }
}

bool update_infinite(Laser& l) {
    auto& a=l.infinite;
    while(l.cursor<24) {
        const Extra& x=a.extras[l.cursor];
        if(x.type==0 || (x.async==0 && l.effects!=0))break;
        ++l.cursor;
        if(x.type==0x80)l.immune=float(x.i[0]);
        else if(x.type==0x400)l.state=3;
        else if(x.type==0x100000)l.body->flags2=(l.body->flags2&~0x1e0u)|(x.i[0]==0?0:0x20);
    }
    if(l.effects!=0) {
        if(l.effects&0x80000000u) {
            float& wait=l.effect_time[31];
            if(int(wait)<=0)l.effects&=~0x80000000u;
            else wait-=stage::g_speed_scale>0.99f && stage::g_speed_scale<1.01f?1.0f:stage::g_speed_scale;
        }
        if(l.immune!=0)--l.immune;
    }
    if(l.length<a.max_length)l.length=std::min(l.length+l.speed*stage::g_speed_scale,a.max_length);
    l.angle=wrap(l.angle+a.angle_step*stage::g_speed_scale);
    l.x=a.origin[0];l.y=a.origin[1];l.z=a.origin[2];
    // 44cae0 replaces the origin with the boss position before adding local offsets.
    if(a.flags&1) {auto* boss=stage::find_enemy(stage::g_enemy_manager->boss_id[0]);if(boss){l.x=boss->x;l.y=boss->y;l.z=boss->z;}}
    l.x+=a.position_step[0]*stage::g_speed_scale;
    l.y+=a.position_step[1]*stage::g_speed_scale;
    l.z+=a.position_step[2]*stage::g_speed_scale;
    add_axis_offset(l,l.angle,a.axis_offset);
    switch(l.state) {
    case 3:if(l.wave1>=a.delay){reset_laser_clock(l);l.state=4;}break;
    case 4:
        if(l.wave1<a.expand){l.width=l.wave_frac*a.max_width/a.expand;break;}
        reset_laser_clock(l);l.state=2;l.width=a.max_width;
        [[fallthrough]];
    case 2:
        if(l.wave1<a.hold)break;
        reset_laser_clock(l);l.state=5;
        [[fallthrough]];
    case 5:if(l.wave1>=a.shrink)return true;else l.width=a.max_width-l.wave_frac*a.max_width/a.shrink;break;
    }
    if(l.state==4 || l.state==2)axis_collision(l,false);
    scale_axis_sprite(l);
    anm_vm_update_self(l.body);if(l.traveled==0)anm_vm_update_self(l.start);
    return false;
}

void clear_one(Laser& l,int kind);
void sample_path(const Path& p,float time,CurveNode& n) {
    const float t=time-p.start,c=std::cos(p.angle),s=std::sin(p.angle);
    n.x=p.pos[0];n.y=p.pos[1];n.z=p.pos[2];n.angle=p.angle;n.length=p.speed;
    if(p.type==0){n.x+=c*p.speed*t;n.y+=s*p.speed*t;}
    else if(p.type==1 && p.angle_step< -990) {
        const float d=(2*p.speed+p.accel*t)*(t+1)*0.5f;n.x+=c*d;n.y+=s*d;n.length=p.speed+p.accel*t;
    } else if(p.type==1) {
        const float vx=c*p.speed+std::cos(p.angle_step)*p.accel,vy=s*p.speed+std::sin(p.angle_step)*p.accel;
        n.x+=vx*t;n.y+=vy*t;n.angle=std::atan2(vy,vx);n.length=std::sqrt(vx*vx+vy*vy);
    } else if(p.type==2) {
        for(int i=0;i<int(t);++i){n.x+=std::cos(n.angle)*n.length;n.y+=std::sin(n.angle)*n.length;n.angle=wrap(n.angle+p.angle_step);n.length+=p.accel;}
        const float fraction=t-std::floor(t);n.x+=fraction*std::cos(n.angle)*n.length;n.y+=fraction*std::sin(n.angle)*n.length;
    }
}
void reverse_path(const Path& p,float time,const CurveNode& prev,CurveNode& n) {
    n=prev;
    if(p.type==0){n.x-=std::cos(p.angle)*p.speed;n.y-=std::sin(p.angle)*p.speed;n.angle=p.angle;n.length=p.speed;}
    else if(p.type==1 && p.angle_step< -990) {
        n.x-=std::cos(prev.angle)*(prev.length-p.accel);n.y-=std::sin(prev.angle)*(prev.length-p.accel);n.length=p.speed-p.accel;
    } else if(p.type==1) {
        const float vx=-std::cos(prev.angle)*prev.length-std::cos(p.angle_step)*p.accel,vy=-std::sin(prev.angle)*prev.length-std::sin(p.angle_step)*p.accel;
        n.x+=vx;n.y+=vy;n.length=std::sqrt(vx*vx+vy*vy);n.angle=std::atan2(vy,vx);
    } else if(p.type==2) {
        const float fraction=time-std::floor(time);
        n.x-=fraction*std::cos(prev.angle)*prev.length;n.y-=fraction*std::sin(prev.angle)*prev.length;
        n.angle=wrap(prev.angle-p.angle_step);n.length=prev.length-p.accel;
        n.x-=(1-fraction)*std::cos(n.angle)*n.length;n.y-=(1-fraction)*std::sin(n.angle)*n.length;
    }
}
void curve_geometry(Laser& l) {
    bool sampled=false;
    for(size_t i=0;i<l.nodes.size();++i) {
        const float time=l.age-float(i);auto& n=l.nodes[i];
        if(time<0){n.x=l.curve.pos[0];n.y=l.curve.pos[1];n.z=l.curve.pos[2];n.angle=l.curve.angle;n.length=l.curve.speed;std::memset(n.cached,0,sizeof(n.cached));continue;}
        for(Path* p=&l.path;p;p=p->next)if(p->start<=time && time<p->end) {
            if(!sampled)sample_path(*p,time,n);else reverse_path(*p,time,l.nodes[i-1],n);break;
        }
        sampled=true;
    }
}
void append_path(Laser& l,const Extra& x) {
    Path* prev=&l.path;while(prev->next)prev=prev->next;
    CurveNode base{};sample_path(*prev,float(x.i[1]),base);prev->end=float(x.i[1]);
    auto* p=new Path{};prev->next=p;p->prev=prev;p->start=float(x.i[1]);p->end=x.i[0]<0?999999:p->start+x.i[0];p->type=x.type==4?1:2;
    p->pos[0]=base.x;p->pos[1]=base.y;p->pos[2]=base.z;p->angle=base.angle;p->speed=base.length;p->accel=x.f[0];p->angle_step=x.f[1];
    p->direction[0]=std::cos(p->angle);p->direction[1]=std::sin(p->angle);
    if(x.i[0]>=0) {
        sample_path(*p,p->end,base);auto* tail=new Path{};p->next=tail;tail->prev=p;tail->start=p->end;tail->end=999999;
        tail->pos[0]=base.x;tail->pos[1]=base.y;tail->pos[2]=base.z;tail->angle=base.angle;tail->speed=base.length;
        tail->direction[0]=std::cos(tail->angle);tail->direction[1]=std::sin(tail->angle);
    }
}
void fire_extra(Laser& l,const Extra& x) {
    const Extra next=extras(l)[l.cursor];
    bullet::Slot slot{};slot.f000=next.i[0];slot.f004=next.i[1];
    slot.f014=x.f[0]<=-999990?l.angle:x.f[0]>=999990?aim(l.x,l.y):x.f[0];slot.f018=x.f[1];
    slot.f01c=x.f[2]<=-999990?l.speed:x.f[2];std::memcpy(&slot.i020,&x.f[3],4);
    const Extra* saved=l.kind==Type::Line?l.line.extras:l.curve.extras;
    std::memcpy(reinterpret_cast<uint8_t*>(&slot)+0x28,saved,24*sizeof(Extra));
    auto* raw=reinterpret_cast<uint8_t*>(&slot);*reinterpret_cast<int16_t*>(raw+0x46c)=int16_t(x.i[2]);*reinterpret_cast<int16_t*>(raw+0x46e)=int16_t(x.i[3]);
    *reinterpret_cast<int16_t*>(raw+0x470)=int16_t(x.i[0]);*reinterpret_cast<int32_t*>(raw+0x480)=x.i[1];slot.type=-1;
    float offset[2];polar(l.angle,l.length,offset);
    slot.x=l.kind==Type::Line?offset[0]+l.x:l.x+offset[0];
    slot.y=l.kind==Type::Line?offset[1]+l.y:l.y+offset[1];
    slot.z=0; // 449aa1 / 451001 explicitly replace the endpoint Z.
    stage::fire_enemy_bullet_slot(slot);
    ++l.cursor;
    if(next.i[2]!=0)clear_one(l,0);
}
void curve_extras(Laser& l) {
    const float timer_step=stage::g_speed_scale>0.99f && stage::g_speed_scale<1.01f?1.0f:stage::g_speed_scale;
    bool completed;
    do {
        completed=false;
        while(l.cursor<24) {
            const Extra x=l.curve.extras[l.cursor];
            if(x.type==0 || (x.async==0 && l.effects) || (x.type&l.effects))break;
            ++l.cursor;int bit=0;while((x.type&(1u<<bit))==0)++bit;
            l.effect[bit]=x;l.effect_time[bit]=0;
            switch(x.type) {
            case 1:l.effects|=1;break;
            case 4:case 8:append_path(l,x);break;
            case 0x10:l.turn_angle=x.f[0];l.turn_speed=x.f[1]<=-999?l.speed:x.f[1];l.turn_count=0;l.effects|=0x10;break;
            case 0x40:if(x.i[0]>0){--l.curve.extras[l.cursor-1].i[0];l.effects|=0x40;}break;
            case 0x80:l.immune=float(x.i[0]);break;
            case 0x100:l.effects|=0x100;l.effect_time[bit]=float(x.i[0]);break;
            case 0x200:
                // 4508a0 uses the same template-bind/first-tick contract.
                anm_vm_bind_script(l.body,static_cast<AnmResource*>(manager->bullet_anm),kBulletTypes[x.i[0]].script+x.i[1]);
                anm_vm_update_self(l.body);break;
            case 0x400:l.state=3;break;
            case 0x800:sound_play_se_at(x.i[0],l.x);break;
            case 0x1000:l.effects|=0x1000;break;
            case 0x2000:fire_extra(l,x);break;
            case 0x8000:l.label=x.i[0];break;
            case 0x10000:l.cursor=x.i[0];break;
            case 0x100000:l.body->flags2=(l.body->flags2&~0x1e0u)|(x.i[0]==0?0:0x20);break;
            case 0x10000000:l.flags=(l.flags&~0x10u)|((x.i[0]&1)?0x10u:0);break;
            case 0x80000000:if(x.i[0]>0){l.effects|=0x80000000u;l.effect_time[31]=float(x.i[0]);}break;
            }
        }
        if(l.effects==0)break;
        for(int bit=0;bit<32;++bit) {
            const uint32_t flag=1u<<bit;if((l.effects&flag)==0)continue;
            const Extra& x=l.effect[bit];float& t=l.effect_time[bit];bool end=false;
            if(flag==0x100){t-=timer_step;if(int(t)<=0)end=true;}
            else if(flag==0x80000000u){if(int(t)<1)end=true;else t-=timer_step;}
            else if(flag==0x10 && x.i[2]==0) {
                // 451290 uses the same stop/turn arithmetic as Line's 44a1f0.
                if(t<x.i[0]){const float speed=l.speed-(t*l.speed)/float(x.i[0]);polar(l.angle,speed,&l.vx);t+=timer_step;}
                else{transform_sound(l);l.angle+=l.turn_angle;l.speed=l.turn_speed;polar(l.angle,l.speed,&l.vx);t=0;end=++l.turn_count>=x.i[1];if(!end)t+=timer_step;}
            }
            if(end){l.effects&=~flag;completed=true;}
        }
        if(l.immune!=0)--l.immune;
    }while(completed);
}
void init_curve(Laser& l) {
    auto& a=l.curve;l.type=a.style;l.color=a.color;l.cursor=a.cursor;l.state=l.field14=2;
    l.body=new_vm(&l,a.style==1?0:3);
    anm_vm_set_script(l.body,static_cast<AnmResource*>(manager->bullet_anm),a.style==1?322:142+a.style);
    l.body->label=2;anm_vm_update_self(l.body);
    l.body->flags2=(l.body->flags2&0x863ffe3fu)|0x6000020;l.body->flags3=(l.body->flags3&~0x200000u)|0x100000;
    l.tip=new_vm(&l,0);anm_vm_bind_script(l.tip,static_cast<AnmResource*>(manager->bullet_anm),56+a.color);
    anm_vm_update_self(l.tip);l.tip->label=2;anm_vm_update_self(l.tip);
    l.tip->flags2=(l.tip->flags2&0x87fffe3fu)|0x4000020;l.tip->flags3=(l.tip->flags3&~0x200000u)|0x100000;
    // 44ed70 computes motion after both VMs have run their initialization.
    l.angle=a.angle;l.width=a.width;l.speed=a.speed;l.x=a.pos[0];l.y=a.pos[1];l.z=a.pos[2];
    if(a.offset!=0){float offset[2];polar(a.angle,a.offset,offset);l.x+=offset[0];l.y+=offset[1];a.pos[0]=l.x;a.pos[1]=l.y;a.offset=0;}
    polar(l.angle,l.speed,&l.vx);
    l.age=a.start_time;l.nodes.resize(a.node_count);
    for(auto& n:l.nodes){n.x=l.x;n.y=l.y;n.z=l.z;n.angle=l.angle;n.length=l.speed;}
    if(a.path_clone) {
        const auto* source=static_cast<const Path*>(a.path_clone);l.path=*source;Path* tail=&l.path;
        for(source=source->next;source;source=source->next){tail->next=new Path(*source);tail->next->prev=tail;tail=tail->next;}
        l.path.prev=nullptr;
        a.path_clone=nullptr;l.cursor=99;
    } else {
        l.path.start=0;l.path.end=999999;l.path.type=0;polar(l.angle,1,l.path.direction);
        l.path.pos[0]=l.x;l.path.pos[1]=l.y;l.path.pos[2]=l.z;l.path.angle=wrap(l.angle);l.path.speed=l.speed;
    }
    curve_geometry(l);if(a.se>=0)sound_play_se_at(a.se,0);
}
int cancel_curve(Laser& l,float x,float y,float a,float b,float angle,int kind,bool rectangle,int respect) {
    if(respect && l.immune!=0)return 0;
    const float c=std::cos(angle),s=std::sin(angle);std::vector<bool> hit(l.nodes.size());int count=0;
    for(size_t i=0;i<l.nodes.size();++i) {
        const auto& n=l.nodes[i];const float dx=n.x-x,dy=n.y-y;
        hit[i]=rectangle?std::fabs(c*dx+s*dy)<=a*0.5f && std::fabs(c*dy-s*dx)<=b*0.5f:dx*dx+dy*dy<=a*a;
        if(hit[i]){++count;if(i%10==0)stage::laser_cancel_effect(n.x,n.y,n.z,kind,209+2*l.color,rectangle);}
    }
    if(count==0)return 0;
    if(count==int(hit.size())){l.flags=(l.flags&~4u)|2;return count;}
    size_t prefix=0;while(prefix<hit.size() && hit[prefix])++prefix;
    if(prefix!=0) {
        const float age_step=stage::g_speed_scale>0.99f && stage::g_speed_scale<1.01f?1.0f:stage::g_speed_scale;
        l.age-=float(prefix)*age_step;
        if(!rectangle){l.nodes.erase(l.nodes.begin(),l.nodes.begin()+prefix);l.curve.node_count=int(l.nodes.size());return count;}
        hit.erase(hit.begin(),hit.begin()+prefix);l.nodes.resize(hit.size());
        if(hit.size()<4){l.flags=(l.flags&~4u)|2;return count;}
    }
    size_t head=0;while(head<hit.size() && !hit[head])++head;
    if(rectangle) {
        for(size_t i=head;i<hit.size();) {
            while(i<hit.size() && hit[i])++i;const size_t start=i;while(i<hit.size() && !hit[i])++i;
            if(i-start>3){CurveArgs args=l.curve;args.node_count=int(i-start);args.se=-1;args.path_clone=&l.path;args.start_time=l.age-float(start);create_laser(2,&args);}
        }
        if(head<4)l.flags=(l.flags&~4u)|2;else l.nodes.resize(head);
    } else {
        size_t tail=head;while(tail<hit.size() && hit[tail])++tail;
        if(tail<hit.size())l.nodes.erase(l.nodes.begin(),l.nodes.begin()+tail);else l.nodes.resize(head);
    }
    l.curve.node_count=int(l.nodes.size());return count;
}
void curve_collision(Laser& l,bool query) {
    float distance=0,graze_x=0,graze_y=0;bool grazed=false;
    for(size_t i=0;i+1<l.nodes.size();++i) {
        const auto n=l.nodes[i];distance+=n.length;if(distance<16)continue;
        float offset[2];polar(n.angle,n.length*0.5f,offset);
        const float px=n.x+offset[0],py=n.y+offset[1];
        // 44f9e4 passes the half-segment offset point, not the stored path node.
        const int collision=player_collision_line(px,py,n.angle,n.length,l.width*0.5f,query);
        if(collision==1)cancel_curve(l,g_player->x,g_player->y,32,32,0,0,true,1);
        else if(collision==2 && !grazed && l.graze_current%3==0){graze_x=px;graze_y=py;grazed=true;}
    }
    if(grazed)stage::player_graze(graze_x,graze_y);
    advance_graze_clock(l);
}
bool update_curve(Laser& l) {
    curve_extras(l);if((l.flags&0x10)==0)curve_geometry(l);
    const float timer_step=stage::g_speed_scale>0.99f && stage::g_speed_scale<1.01f?1.0f:stage::g_speed_scale;
    bool outside=true;for(const auto& n:l.nodes)if(n.x>-192-l.width && n.x<192+l.width && n.y>-l.width && n.y<448+l.width){outside=false;break;}
    if(int(l.outside)>0 || (l.effects&0x100))l.outside-=timer_step;
    else if(outside)return true;
    curve_collision(l,false);anm_vm_update(l.body);anm_vm_update(l.tip);l.age+=timer_step;return false;
}
void draw_curve(Laser& l) {
#ifdef __EMSCRIPTEN__
    web_presentation::DrawOwner draw_owner(l.body);
#endif
    auto& vertices=l.vertices;vertices.resize(l.nodes.size()*2);
    const float half_width=l.curve.width*0.5f;
    float u=0;const float u_step=1.0f/float(l.nodes.size()-1);
    // 4505af/4507e5: these XYZRHW vertices already use the first @R's pixel space.
    const float origin_x = float(int(640 * gfx_render_scale()) / 2);
    const float origin_y = float((int(480 * gfx_render_scale()) - 448) / 2);
    for(size_t i=0;i<l.nodes.size();++i) {
        const auto& n=l.nodes[i];
        for(int side=0;side<2;++side) {
            const float turn=side==0?pi*0.5f:-pi*0.5f;
            float normal=wrap(n.angle+turn);
            if(i)normal=wrap(normal+wrap(wrap(l.nodes[i-1].angle+turn)-normal)*0.5f);
            const float x=std::cos(normal)*half_width,y=std::sin(normal)*half_width;
            vertices[i*2+side]={n.x+x+origin_x,n.y+y+origin_y,
                0,1,0xffffffff,u,l.body->uv[side==0?0:2][1]};
        }
        u+=u_step;
    }
    // 480f70: custom strip vertices retain white color, but obey VM visibility/sampling.
    if((l.body->flags2&3)==3 && (l.body->color>>24)!=0) {
    anm_flush_batch(); // 480fa6: custom curve strips follow pending ANM quads.
    gfx_set_texture(l.body->texture);
    gfx_set_render_state(GfxDepthTest,false);gfx_set_render_state(GfxLighting,false);gfx_set_render_state(GfxCull,GfxCullNone);
    gfx_set_render_state(GfxBlend,true);
    // 48100c..48105a: strip FVF/arguments precede the shared VM state contract.
    gfx_set_vertex_format(GfxScreenPosition|GfxVertexColor|GfxTextureCoordinates);
    gfx_set_texture_stage(GfxColorArgument2,GfxDiffuse);
    gfx_set_texture_stage(GfxAlphaArgument2,GfxDiffuse);
    anm_apply_blend(l.body);
    gfx_set_texture_stage(GfxColorOperation,GfxModulate);gfx_set_texture_stage(GfxColorArgument1,GfxTexture);gfx_set_texture_stage(GfxColorArgument2,GfxDiffuse);
    gfx_set_texture_stage(GfxAlphaOperation,GfxModulate);gfx_set_texture_stage(GfxAlphaArgument1,GfxTexture);gfx_set_texture_stage(GfxAlphaArgument2,GfxDiffuse);
    gfx_draw_vertices(GfxTriangleStrip,uint32_t(vertices.size()-2),vertices.data(),sizeof(CurveVertex));
    }
    if(int(l.age)<=int(l.nodes.size())) {
        const auto& tail=l.nodes.back();position_vm(l.tip,tail.x,tail.y,tail.z);anm_draw_vm(l.tip);
    }
}

void draw_axis(Laser& l) {
    position_vm(l.body,l.x,l.y,l.z);l.body->rot_z=wrap(l.angle+pi*0.5f);l.body->flags2|=4;anm_draw_vm(l.body);
    if(l.kind==Type::Line) {
        position_vm(l.tip,l.x+std::cos(l.angle)*l.length,l.y+std::sin(l.angle)*l.length,l.z);anm_draw_vm(l.tip);
        if(l.traveled==0){position_vm(l.start,l.x,l.y,l.z);anm_draw_vm(l.start);}
    } else if(l.traveled==0){position_vm(l.start,l.x,l.y,l.z);anm_draw_vm(l.start);}
}
void clear_one(Laser& l,int kind) {
    if(l.kind==Type::Beam){l.flags=(l.flags&~4u)|2;return;}
    if(l.kind==Type::Curve) {
        // 452590 creates every third node's animation without calling 4290e0.
        for(size_t i=0;i<l.nodes.size();i+=3)
            stage::laser_cancel_animation(l.nodes[i].x,l.nodes[i].y,l.nodes[i].z,209+2*l.color,false);
        l.state=1;return;
    }
    // 44c469/44e858 use the same radius-8 polar result and repeated radius-16
    // steps as partial cancellation, before marking state 1 for later removal.
    float offset[2];polar(l.angle,8,offset);
    float x=l.x+offset[0],y=l.y+offset[1];
    const float step_x=offset[0]+offset[0],step_y=offset[1]+offset[1];
    for(float step=8;step+8<l.length;step+=16) {
        if(l.kind==Type::Line || (x+16>-192 && x-16<192 && y+16>0 && y-16<448)) {
            // Full cancellation ticks and queues the animation before 4290e0;
            // the four partial-cancellation callbacks request the reward first.
            stage::laser_cancel_animation(x,y,l.z,cancel_animation_script(l,false),false);
            stage::cancel_bullet_point(x,y,l.z,kind);
        }
        x+=step_x;y+=step_y;
    }
    l.state=1;
}
} // namespace

int sprite_for_vm(const AnmVm* vm,int logical) {
    const auto* l=static_cast<const Laser*>(vm->callback_object);
    if(vm->sprite_callback==3)return 524+l->color;
    return kBulletTypes[l->type].sprite<0?logical:kBulletSprites[l->type][l->color*4+logical];
}

void create_laser(int32_t type,const void* args) {
    if(manager->count>0x1ff)return;
    auto* l=new Laser{};l->kind=static_cast<Type>(type);
    // 448170: every derived object starts its common clock at -1 / 0 / 0.
    reset_laser_clock(*l);
    l->prev=manager->tail;manager->tail->next=l;manager->tail=l;++manager->count;
    // 448940..448956: wrap the increment, then apply the signed lower bound.
    ++manager->field79c;
    if(static_cast<int32_t>(manager->field79c)<0x10000)manager->field79c=0x10000;
    l->label=int32_t(manager->field79c);
    if(l->kind!=Type::Beam){
        l->outside=30;l->delay=3;l->graze_previous=-1;l->graze_clock_flags=1;
    }
    if(l->kind==Type::Line) {
        l->line=*static_cast<const LineArgs*>(args);auto& a=l->line;l->type=a.type;l->color=a.color;l->cursor=a.cursor;
        compare_laser_birth(l,&a);
        l->state=2;
        // 4490d0: callback survives raw initialization; label 2 then ticks self.
        l->body=new_vm(l,2);
        anm_vm_set_script(l->body,static_cast<AnmResource*>(manager->bullet_anm),kBulletTypes[l->type].script);
        l->body->label=2;anm_vm_update_self(l->body);
        l->body->flags2=(l->body->flags2&0x863ffe3fu)|0x6000020;
        l->body->flags3=(l->body->flags3&~0x200000u)|0x100000;
        l->start=new_vm(l,0);anm_vm_bind_script(l->start,static_cast<AnmResource*>(manager->bullet_anm),l->color+56);
        anm_vm_update_self(l->start);l->start->label=2;anm_vm_update_self(l->start);
        l->start->flags2=(l->start->flags2&0x87fffe3fu)|0x4000020;
        l->start->flags3=(l->start->flags3&~0x200000u)|0x100000;
        l->tip=new_vm(l,0);
        anm_vm_bind_script(l->tip,static_cast<AnmResource*>(manager->bullet_anm),l->color+((l->type<0x12||l->type==0x26)?0x5b:0x53));
        anm_vm_update_self(l->tip);
        if(l->type<0x12||l->type==0x26)l->tip->flags2=(l->tip->flags2&0xfffffe3fu)|0x20;
        l->tip->flags3=(l->tip->flags3&~0x200000u)|0x100000;
        if(a.se>=0)sound_play_se_at(a.se,0);
        // 4493e0..44948f compute motion after ANM and sound initialization.
        l->angle=a.angle;l->speed=a.speed;l->length=a.start_length;l->width=a.width;
        l->x=a.pos[0];l->y=a.pos[1];l->z=a.pos[2];
        if(a.offset!=0){float offset[2];polar(l->angle,a.offset,offset);l->x+=offset[0];l->y+=offset[1];}
        l->traveled=a.start_length>a.max_length?0.01f:0;
        polar(l->angle,l->speed,&l->vx);
    } else if(l->kind==Type::Infinite) {
        l->infinite=*static_cast<const InfiniteArgs*>(args);auto& a=l->infinite;
        l->type=a.type;l->color=a.color;l->cursor=a.cursor;l->angle=a.angle;l->length=a.start_length;l->width=2;l->speed=a.growth;l->state=3;l->field14=1;l->label=a.label;
        l->x=a.origin[0];l->y=a.origin[1];l->z=a.origin[2];
        add_axis_offset(*l,a.angle,a.axis_offset);
        // 44c870 uses the same raw-body/template-start initialization order.
        l->body=new_vm(l,2);
        anm_vm_set_script(l->body,static_cast<AnmResource*>(manager->bullet_anm),kBulletTypes[l->type].script);
        l->body->label=2;anm_vm_update_self(l->body);
        l->body->flags2=(l->body->flags2&0x863ffe3fu)|0x6000020;
        l->body->flags3=(l->body->flags3&~0x200000u)|0x100000;
        l->start=new_vm(l,0);anm_vm_bind_script(l->start,static_cast<AnmResource*>(manager->bullet_anm),l->color+56);
        anm_vm_update_self(l->start);l->start->label=2;anm_vm_update_self(l->start);
        l->start->flags2=(l->start->flags2&0x87fffe3fu)|0x4000020;
        l->start->flags3=(l->start->flags3&~0x200000u)|0x100000;
        if(a.se>=0)sound_play_se_at(a.se,0);
    } else if(l->kind==Type::Curve) {
        l->curve=*static_cast<const CurveArgs*>(args);init_curve(*l);
    } else if(l->kind==Type::Beam) {
        init_beam(*l,args);
    }
}
void compare_lines() {
    for(Object* n=manager->head;n;n=n->next) {
        const auto& l=*static_cast<const Laser*>(n);
        if(l.kind!=Type::Line)continue;
        // Line has no Infinite state clock. Its private elapsed clock (+48)
        // advances with the manager's +20 clock on every surviving update.
        const float timers[]={l.outside,l.delay,l.immune,0,l.graze_fraction,l.wave_frac};
        compare_laser_line(n,&l.line,l.cursor,l.effects,timers);
    }
}
Object* find(int32_t id){if(id==0)return nullptr;for(auto* n=manager->head;n;n=n->next)if(n->label==id)return n;return nullptr;}
void clear_lasers(int32_t kind){for(Object* n=manager->head;n;){Object* next=n->next;if(n->state!=1)clear_one(*static_cast<Laser*>(n),kind);n=next;}}
void clear_phase_lasers() {
    // 448fa0 resets the laser cancellation timer and immunity before clearing.
    for(Object* object=manager->head;object;) {
        Object* next=object->next;auto& laser=*static_cast<Laser*>(object);
        laser.outside=0;laser.immune=0;clear_one(laser,1);object=next;
    }
}
int cancel_circle(float x,float y,float radius,int32_t kind,int respect,int stack_bytes) {
    const int aligned_depth=border_cancel_depth(stack_bytes);
    const uint32_t source=compare_cancel_source();
    const uint32_t boundary=source==0?0:1;
    if(compare_cancel_boundary(boundary)) {
        for(auto* n=manager->head;n;n=n->next) {
            auto& l=*static_cast<Laser*>(n);
            if(l.kind==Type::Line && l.label==0x10014)
                compare_cancel_line(boundary,l.label,l.flags,l.state,&l.x,l.line.max_length,l.immune);
        }
    }
    int count=0;for(Object* n=manager->head;n;){Object* next=n->next;
        auto& l=*static_cast<Laser*>(n);
        if(n->state!=1 && l.kind!=Type::Beam) {
            count+=l.kind==Type::Curve?cancel_curve(l,x,y,radius,0,0,kind,false,respect):cancel_axis(l,x,y,radius,0,0,kind,false,respect,aligned_depth);
        }
        n=next;
    }
    if(source!=0 && compare_cancel_boundary(2)) {
        for(auto* n=manager->head;n;n=n->next) {
            auto& l=*static_cast<Laser*>(n);
            if(l.kind==Type::Line && l.label==0x10014)
                compare_cancel_line(2,l.label,l.flags,l.state,&l.x,l.line.max_length,l.immune);
        }
    }
    return count;
}
int cancel_rectangle(float x,float y,float w,float h,float angle,int respect,int stack_bytes) {
    const int aligned_depth=border_cancel_depth(stack_bytes);
    int count=0;for(Object* n=manager->head;n;){Object* next=n->next;auto& l=*static_cast<Laser*>(n);
        if(n->state!=1 && (n->flags&1) && l.kind!=Type::Beam)count+=l.kind==Type::Curve?cancel_curve(l,x,y,w,h,angle,0,true,respect):cancel_axis(l,x,y,w,h,angle,0,true,respect,aligned_depth);
        n=next;
    }return count;
}
void freeze(bool value){for(auto* n=manager->head;n;n=n->next){if(value)n->flags|=8;else n->flags&=~8u;}}
void set_origin(int id,float x,float y){if(auto* l=static_cast<Laser*>(find(id))){l->x=x;l->y=y;l->z=0;if(l->kind==Type::Infinite){l->infinite.origin[0]=x;l->infinite.origin[1]=y;l->infinite.origin[2]=0;}else if(l->kind==Type::Line){l->line.pos[0]=x;l->line.pos[1]=y;l->line.pos[2]=0;}else if(l->kind==Type::Curve){l->curve.pos[0]=x;l->curve.pos[1]=y;l->curve.pos[2]=0;}else if(l->kind==Type::Beam){l->beam->args.origin[0]=x;l->beam->args.origin[1]=y;l->beam->args.origin[2]=0;}}}
void set_position_step(int id,float x,float y){if(auto* l=static_cast<Laser*>(find(id))){if(l->kind==Type::Infinite){l->infinite.position_step[0]=x;l->infinite.position_step[1]=y;l->infinite.position_step[2]=0;}else if(l->kind==Type::Line){l->line.angle=x;l->line.max_length=y;l->line.start_length=0;}else if(l->kind==Type::Curve){l->curve.angle=x;l->curve.width=y;l->curve.speed=0;}else if(l->kind==Type::Beam){l->beam->args.position_step[0]=x;l->beam->args.position_step[1]=y;l->beam->args.position_step[2]=0;}}}
void set_angle_step(int id,float v){if(auto* l=static_cast<Laser*>(find(id))){if(l->kind==Type::Infinite)l->infinite.angle_step=v;else if(l->kind==Type::Line)l->line.width=v;else if(l->kind==Type::Curve)std::memcpy(&l->curve.color,&v,4);else if(l->kind==Type::Beam)l->beam->args.angle_step=v;}}
void clear_tag(int label){for(Object* n=find(label);n;n=find(label)){clear_one(*static_cast<Laser*>(n),0);n->label=0;}}
void set_beam_flag(int id,int v){if(auto* l=static_cast<Laser*>(find(id)))if(l->kind==Type::Beam)l->beam->args.flags=(l->beam->args.flags&~1u)|(v&1);}

// 4038a0 is shared by Line reflection and the Extra edge emitter.
static bool segment_intersection(float ax,float ay,float bx,float by,
                                      float cx,float cy,float dx,float dy,
                                      float& x,float& y) {
    const float side_c=(cy-ay)*(ax-bx)+(ax-cx)*(ay-by);
    const float side_d=(ax-dx)*(ay-by)+(dy-ay)*(ax-bx);
    if(side_d*side_c>0)return false;
    if(side_c==0 && side_d==0) {
        float left=ax,bottom=ay,right=bx,top=by;
        if(bx<ax){left=bx;bottom=by;right=ax;top=ay;}
        float edge_left=cx,edge_bottom=cy,edge_right=dx,edge_top=dy;
        if(dx<cx){edge_left=dx;edge_bottom=dy;edge_right=cx;edge_top=cy;}
        // 4039cd..4039f7: each JB also rejects an unordered bound comparison.
        if(!(edge_right>=left && edge_top>=bottom && right>=edge_left && top>=edge_bottom))return false;
    } else if(((ay-cy)*(cx-dx)+(cx-ax)*(cy-dy))*
              ((by-cy)*(cx-dx)+(cx-bx)*(cy-dy))>0)return false;
    const bool axis_sloped=!(std::fabs(bx-ax)<0.01f);
    const bool edge_sloped=!(std::fabs(dx-cx)<0.01f);
    const float axis_slope=axis_sloped?(by-ay)/(bx-ax):0;
    const float axis_intercept=axis_sloped?ay-((by-ay)*ax)/(bx-ax):ax;
    const float edge_slope=edge_sloped?(dy-cy)/(dx-cx):0;
    const float edge_intercept=edge_sloped?cy-((dy-cy)*cx)/(dx-cx):cx;
    if(axis_sloped) {
        if(edge_sloped) {
            x=(edge_intercept-axis_intercept)/(axis_slope-edge_slope);
            y=((edge_intercept-axis_intercept)*axis_slope)/(axis_slope-edge_slope)+axis_intercept;
        } else {x=cx;y=axis_slope*cx+axis_intercept;}
        return true;
    }
    if(edge_sloped){x=ax;y=edge_slope*ax+edge_intercept;return true;}
    if(std::fabs(ax-cx)<0.001f){x=ax;y=ay;return true;}
    return false;
}

// 404080 as called by both border emitters. Only XY is written, including
// the one-crossing case; no output is touched when the finite axis misses.
static bool border_intersections(const Object& object,float* near_point,float* far_point) {
    constexpr float corners[4][2]={{-192,0},{-192,448},{192,448},{192,0}};
    const float angle=object.angle;
    const float sn=float(std::sin(double(angle))),cs=float(std::cos(double(angle)));
    const float dx=cs*1000.0f-sn*0.0f,dy=cs*0.0f+sn*1000.0f;
    const float ax=object.x-dx,ay=object.y-dy,bx=object.x+dx,by=object.y+dy;
    float points[2][2];int count=0;
    for(int edge=0;edge<4 && count<2;++edge) {
        const auto& from=corners[edge];const auto& to=corners[(edge+1)%4];
        if(segment_intersection(ax,ay,bx,by,from[0],from[1],to[0],to[1],
                                points[count][0],points[count][1]))++count;
    }
    if(count==0)return false;
    int near_index=0,far_index=count-1;
    if(count==2) {
        const float first=(ax-points[0][0])*(ax-points[0][0])+(ay-points[0][1])*(ay-points[0][1]);
        const float second=(ax-points[1][0])*(ax-points[1][0])+(ay-points[1][1])*(ay-points[1][1]);
        // 4043d3 JBE selects the second point for ties and unordered distances.
        if(!(second>first)){near_index=1;far_index=0;}
    }
    near_point[0]=points[near_index][0];near_point[1]=points[near_index][1];
    far_point[0]=points[far_index][0];far_point[1]=points[far_index][1];
    return true;
}

// 439020 / 4391a0 (ECL637): the native list includes every laser type.
void spawn_extra_border_enemies(int effect,bool from_ecl637) {
    // 42ffe4 invokes a registered callback at a different native stack depth.
    stage::EclBorderStackWords registered_words;
    auto& words=from_ecl637?ecl_border_stack():registered_words;
    for(Object* object=manager->head;object;object=object->next) {
        float near_point[2],far_point[2],direction[2];
        if(!border_intersections(*object,near_point,far_point))continue;
        // 43a2b0 uses x87 FSINCOS here, separately from 404080's double trig.
        polar(object->angle,1.0f,direction);
        const float xy=(far_point[1]-object->y)*direction[1]+(far_point[0]-object->x)*direction[0];
        // thprac THMainHook omits the Z term in both Momoyo spell 6 callbacks.
#if TH18_THPRAC
        const float dot = xy;
#else
        const float dot = xy + (words.far_z - object->z) * words.direction_z;
#endif
        const float* selected=near_point;
        if(dot>=1.0f) {
            selected=far_point;
            words.near_z=words.far_z; // 439109 / 439289 also copy the third word.
        }
        stage::SpawnArgs args{};
        args.x=selected[0];args.y=selected[1];args.arg2=std::bit_cast<int32_t>(words.near_z);args.health=10000;
        compare_border_spawn(effect,object->label,selected==far_point,args.x,args.y,args.arg2);
        stage::create_enemy(effect==2?"BossCard6_et":"BossCard6_et2",args);
    }
}

Manager* create_manager() {
    auto* m=new Manager{};m->field79c=0x10000;manager=m;
    m->bullet_anm=anm_get(7,"bullet.anm");
    if(m->bullet_anm==nullptr) {destroy_manager(m);return nullptr;} // 442cae -> 448650.
    m->task_logic=thread_create(update_task);m->task_logic->flags&=~2u;
    thread_set_priority(m->task_logic,0x1c);thread_set_ctx(m->task_logic,m);thread_enqueue_logic(m->task_logic);
    m->task_render=thread_create(render_task);m->task_render->flags&=~2u;
    thread_set_priority(m->task_render,0x24);thread_set_ctx(m->task_render,m);thread_enqueue_render(m->task_render);
    m->tail=reinterpret_cast<Object*>(&m->root_vtable);return m;
}
void reset_manager(Manager* m) {
    for(Object* n=m->head;n;) {
        Object* next=n->next;
        n->prev->next=next;
        if(next)next->prev=n->prev;
        free_laser(static_cast<Laser*>(n));
        n=next;
    }
    m->head=nullptr;m->count=0;m->tail=reinterpret_cast<Object*>(&m->root_vtable);
}
void destroy_manager(Manager* m) {
    thread_remove(m->task_logic);thread_remove(m->task_render);
    reset_manager(m);
    manager=nullptr;delete m;
}
int32_t update(Manager* m) {
    for(Object* n=m->head;n;){Object* next=n->next;auto& l=*static_cast<Laser*>(n);
        if(n->flags&6)n->flags=(((n->flags+2)^n->flags)&6)^n->flags;
        bool remove=(n->flags&6)>=4 || n->state==1;
        if(!remove) {
            if(n->flags&8){if(l.kind==Type::Line || l.kind==Type::Infinite)axis_collision(l,true);else if(l.kind==Type::Curve)curve_collision(l,true);}
            else {
                remove=l.kind==Type::Line?update_line(l):l.kind==Type::Infinite?update_infinite(l):l.kind==Type::Curve?update_curve(l):false;
                if(!remove) {
                    n->field24=0;n->wave0=n->wave1;
                    const float speed=stage::g_speed_scale;
                    if(speed>0.99f && speed<1.01f){++n->wave1;n->wave_frac+=1;}
                    else {n->wave_frac+=speed;n->wave1=int(n->wave_frac);}
                    n->flags|=1;
                }
            }
        }
        if(remove) {
            // 448760 traverses the saved next, but unlinks through the live next:
            // reflection/splitting may have appended a new tail during this update.
            Object* linked_next=n->next;
            --m->count;n->prev->next=linked_next;if(linked_next)linked_next->prev=n->prev;
            if(m->tail==n)m->tail=n->prev;free_laser(&l);
        }
        n=next;
    }return 1;
}
ThreadStatus update_task(void* ctx) {
    const uint32_t flags=stage_session_flags();
    if(flags&0x405u)return THREAD_CONTINUE;
    if(flags&2u) {
        const float speed=stage::g_speed_scale;
        stage::g_speed_scale=0;
        update(static_cast<Manager*>(ctx));
        stage::g_speed_scale=speed;
    } else if(!stage::shop_active())update(static_cast<Manager*>(ctx));
    return THREAD_CONTINUE;
}
ThreadStatus render_task(void* ctx) {
    if(stage_session_flags()&4)return THREAD_CONTINUE;
    for(Object* n=static_cast<Manager*>(ctx)->head;n;n=n->next)if(n->state!=1) {auto& l=*static_cast<Laser*>(n);if(l.kind==Type::Line||l.kind==Type::Infinite)draw_axis(l);else if(l.kind==Type::Curve)draw_curve(l);}
    return THREAD_CONTINUE;
}
} // namespace laser
