#include "pc_sim.h"
#include "assets_init.h"
#include "chest_target_image.h"
#include "reveal_view.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

#define O REMOTE_KEY_LOOKBON_BTN_O
#define ESC REMOTE_KEY_LOOKBON_BTN_BACK
#define UP REMOTE_KEY_LOOKBON_JOY_UP
#define DOWN REMOTE_KEY_LOOKBON_JOY_DOWN
#define RIGHT REMOTE_KEY_LOOKBON_JOY_RIGHT
#define C REMOTE_KEY_LOOKBON_BTN_C
#define D REMOTE_KEY_LOOKBON_BTN_D
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL line %d: %s at %llu ms\n",__LINE__,#x,(unsigned long long)pc_now()); return 1; } } while(0)
#define STEP(x) do { int rc=(x); if(rc) return rc; } while(0)

static void key(uint32_t k)
{
    printf("EVENT %llu key=0x%x\n",(unsigned long long)pc_now(),k);
    pc_key(k);
}
static void click(int x,int y)
{
    printf("EVENT %llu click=%d,%d\n",(unsigned long long)pc_now(),x,y);
    pc_click(x,y);
}
static void click_logical(int x,int y)
{
    printf("EVENT %llu logical_click=%d,%d\n",(unsigned long long)pc_now(),x,y);
    pc_click_logical(x,y);
}
static void at(uint64_t start,uint64_t elapsed)
{
    uint64_t target=start+elapsed, now=pc_now();
    if(target>now) pc_advance(target-now);
    printf("EVENT %llu (elapsed %llu)\n",(unsigned long long)pc_now(),
           (unsigned long long)(pc_now()-start));
}
static lv_obj_t *find_label(lv_obj_t *obj,const char *text,bool exact)
{
    if(lv_obj_has_flag(obj,LV_OBJ_FLAG_HIDDEN)) return NULL;
    if(lv_obj_check_type(obj,&lv_label_class)) {
        const char *s=lv_label_get_text(obj);
        if(exact ? !strcmp(s,text) : strstr(s,text)!=NULL) return obj;
    }
    for(unsigned i=0;i<lv_obj_get_child_count(obj);i++) {
        lv_obj_t *found=find_label(lv_obj_get_child(obj,i),text,exact);
        if(found) return found;
    }
    return NULL;
}
static lv_obj_t *label(const char *text) { return find_label(lv_scr_act(),text,true); }
static bool has(const char *text) { return find_label(lv_scr_act(),text,false)!=NULL; }
static const void *resolved_image_src(const char *src)
{
    if(!src) return NULL;
    if(!strcmp(src,APP_ASSET_REVEAL_HALF)) return reveal_view_asset_src(REVEAL_ASSET_HALF);
    if(!strcmp(src,APP_ASSET_REVEAL_CHEST)) return reveal_view_asset_src(REVEAL_ASSET_CHEST);
    if(!strcmp(src,APP_ASSET_REVEAL_HEAD)) return reveal_view_asset_src(REVEAL_ASSET_HEAD);
    return src;
}
static lv_obj_t *find_image(lv_obj_t *obj,const char *src)
{
    if(lv_obj_has_flag(obj,LV_OBJ_FLAG_HIDDEN)) return NULL;
    if(lv_obj_check_type(obj,&lv_image_class)) {
        const void *s=lv_image_get_src(obj);
        if(s) {
            lv_image_src_t type=lv_image_src_get_type(s);
            const void *want=resolved_image_src(src);
            if(!src ? type==LV_IMAGE_SRC_FILE :
               s==want || (type==LV_IMAGE_SRC_FILE&&lv_image_src_get_type(want)==LV_IMAGE_SRC_FILE&&!strcmp(s,want)))
                return obj;
        }
    }
    for(unsigned i=0;i<lv_obj_get_child_count(obj);i++) {
        lv_obj_t *found=find_image(lv_obj_get_child(obj,i),src);
        if(found) return found;
    }
    return NULL;
}
static lv_obj_t *image(const char *src) { return find_image(lv_scr_act(),src); }
static bool reveal_fullscreen_image(lv_obj_t *obj)
{
    if(!obj||lv_obj_get_width(obj)!=480||lv_obj_get_height(obj)!=800||
       lv_image_get_inner_align(obj)!=LV_IMAGE_ALIGN_STRETCH) return false;
    lv_image_header_t header={0};
    const void *src=lv_image_get_src(obj);
    return src&&lv_image_decoder_get_info(src,&header)==LV_RESULT_OK&&header.h>=header.w;
}
static lv_area_t bounds(lv_obj_t *obj)
{
    lv_area_t a={0}; if(obj) lv_obj_get_coords(obj,&a); return a;
}
static bool selected(const char *text)
{
    lv_obj_t *l=label(text);
    return l && lv_color_eq(lv_obj_get_style_bg_color(lv_obj_get_parent(l),0),lv_color_hex(0x2d5f83));
}
static bool main_menu(void) { return label("射击训练") && label("5  隐显目标"); }
static bool motion_menu(void) { return label("运动目标") && label("训练模式") && label("考试模式"); }
static bool reveal_menu(void) { return label("隐显目标") && label("步") && label("轻") && label("狙"); }
static int enter_motion(unsigned mode)
{
    CHECK(main_menu()); click(400,337); CHECK(motion_menu());
    click(400,154+mode*78); CHECK(label(mode?"考试模式":"训练模式"));
    CHECK(label("准备开始")); return 0;
}
static int enter_reveal(unsigned mode)
{
    CHECK(main_menu()); click(400,407); CHECK(reveal_menu());
    CHECK(pc_display_rotation()==90&&pc_logical_width()==480&&pc_logical_height()==800);
    click_logical(240,258+mode*140);
    CHECK(label(mode==2?"开始":"向第一地段前进")); return 0;
}
static int back_to_main(void)
{
    key(ESC); CHECK(motion_menu() || reveal_menu());
    key(ESC); CHECK(main_menu()); return 0;
}
static bool black(void)
{
    for(int y=0;y<PC_H;y+=8) for(int x=0;x<PC_W;x+=8)
        if(pc_pixel(x,y)!=0) return false;
    return true;
}
static bool image_content(lv_obj_t *obj)
{
    if(!obj) return false;
    lv_area_t a=bounds(obj);
    if(pc_display_rotation()==90) {
        lv_area_t physical={
            .x1=PC_W-1-a.y2,.y1=a.x1,
            .x2=PC_W-1-a.y1,.y2=a.x2
        };
        a=physical;
    } else if(pc_display_rotation()==180) {
        lv_area_t physical={
            .x1=PC_W-1-a.x2,.y1=PC_H-1-a.y2,
            .x2=PC_W-1-a.x1,.y2=PC_H-1-a.y1
        };
        a=physical;
    } else if(pc_display_rotation()==270) {
        lv_area_t physical={
            .x1=a.y1,.y1=PC_H-1-a.x2,
            .x2=a.y2,.y2=PC_H-1-a.x1
        };
        a=physical;
    }
    unsigned count=0;
    for(int y=a.y1<0?0:a.y1;y<=a.y2&&y<PC_H;y+=3)
        for(int x=a.x1<0?0:a.x1;x<=a.x2&&x<PC_W;x+=3)
            if(pc_pixel(x,y)!=0) count++;
    return count>10;
}

static int w01(void)
{
    static const char *names[]={"1  联动瞄准模拟","2  圆靶四点校准","3  胸环靶四点校准","4  运动目标","5  隐显目标"};
    CHECK(pc_window_visible());
    for(unsigned i=0;i<5;i++) {
        lv_obj_t *l=label(names[i]); CHECK(l);
        lv_area_t a=bounds(lv_obj_get_parent(l)); CHECK(a.y1>=0&&a.y2<480&&a.x2<800);
    }
    CHECK(selected(names[0])); CHECK(pc_window_key(40)); CHECK(selected(names[1]));
    CHECK(pc_window_key(38)); CHECK(selected(names[0]));
    CHECK(pc_screenshot("W01_main.png"));
    CHECK(pc_window_resize(1000,600));
    CHECK(pc_window_click(500,422)); CHECK(motion_menu());
    CHECK(pc_window_key(27)); CHECK(main_menu());
    CHECK(pc_window_resize(800,480)); CHECK(pc_window_visible());
    return 0;
}
static int w02(void)
{
    CHECK(main_menu());
    for(unsigned i=0;i<5;i++) key(DOWN);
    CHECK(selected("1  联动瞄准模拟"));
    key(UP); CHECK(selected("5  隐显目标"));
    click(400,337); CHECK(motion_menu()); CHECK(pc_screenshot("W02_motion_menu.png"));
    for(unsigned i=0;i<2;i++) {
        click(400,154+i*78); CHECK(label("准备开始"));
        key(ESC); CHECK(motion_menu());
    }
    key(ESC); CHECK(main_menu()); click(400,407); CHECK(reveal_menu());
    CHECK(pc_display_rotation()==90&&pc_logical_width()==480&&pc_logical_height()==800);
    CHECK(pc_screenshot("W02_reveal_menu.png"));
    for(unsigned i=0;i<3;i++) {
        click_logical(240,258+i*140); CHECK(label(i==2?"开始":"向第一地段前进"));
        click_logical(400,32); CHECK(reveal_menu());
    }
    key(ESC); CHECK(main_menu());
    CHECK(pc_display_rotation()==0&&pc_logical_width()==800&&pc_logical_height()==480);
    key(DOWN); CHECK(selected("1  联动瞄准模拟"));
    return 0;
}
static int w03(void)
{
    click(400,127); CHECK(label("1 联动瞄准")); CHECK(image("A:front_sight.png"));
    CHECK(pc_pixel(0,0)==0xffffff); CHECK(label("未瞄准"));
    CHECK(lv_color_eq(lv_obj_get_style_text_color(label("1 联动瞄准"),0),lv_color_hex(0x17202a)));
    CHECK(lv_color_eq(lv_obj_get_style_text_color(label("未瞄准"),0),lv_color_hex(0x17202a)));
    lv_obj_t *front=lv_obj_get_parent(image("A:front_sight.png"));
    lv_obj_t *outline=lv_obj_get_child(front,1);
    CHECK(lv_obj_get_width(front)==115&&lv_obj_get_height(front)==156);
    CHECK(lv_obj_check_type(outline,&lv_line_class));
    CHECK(lv_obj_get_style_line_width(outline,0)==12);
    lv_obj_t *ring=lv_obj_get_child(lv_scr_act(),-1);
    CHECK(lv_obj_get_style_border_width(ring,0)==14);
    lv_area_t initial=bounds(ring);
    CHECK(initial.x2-initial.x1+1==150&&initial.y2-initial.y1+1==150);
    CHECK(pc_screenshot("W03_aim_initial.png"));
    lv_area_t a=bounds(ring); key(RIGHT); lv_area_t b=bounds(ring);
    CHECK(b.x1-a.x1==4);
    key(C); lv_area_t c=bounds(ring); CHECK(c.x2-c.x1==b.x2-b.x1+12);
    key(D);
    for(unsigned i=0;i<33;i++) key(RIGHT);
    for(unsigned i=0;i<13;i++) key(DOWN);
    CHECK(label("未瞄准"));
    CHECK(pc_screenshot("W03_aim_too_small.png"));
    for(unsigned i=0;i<3;i++) key(C);
    CHECK(label("已瞄准"));
    CHECK(lv_color_eq(lv_obj_get_style_text_color(label("已瞄准"),0),lv_color_hex(0x087a3e)));
    CHECK(pc_screenshot("W03_aim_just_enclosed.png"));
    key(D); CHECK(label("未瞄准"));
    key(C); CHECK(label("已瞄准"));
    for(unsigned i=0;i<8;i++) key(C);
    CHECK(label("已瞄准"));
    pc_pointer(340,200,true); pc_pointer(370,230,true); pc_pointer(370,230,false);
    c=bounds(ring); CHECK(abs((c.x1+c.x2)/2-370)<=1);
    key(O); CHECK(label("联动瞄准"));
    lv_obj_t *target_image=image(CHEST_TARGET_IMAGE_SRC); CHECK(target_image);
    lv_obj_t *target=lv_obj_get_parent(target_image);
    CHECK(lv_obj_get_width(target)==450&&lv_obj_get_height(target)==450);
    lv_area_t ta=bounds(target);
    CHECK(ta.x1>=0&&ta.y1>=0&&ta.x2<800&&ta.y2<480);
    pc_refresh();
    CHECK(pc_pixel(25,0)==0xffffff);
    lv_area_t before=bounds(image("A:front_sight.png")); key(RIGHT);
    lv_area_t after=bounds(image("A:front_sight.png")); CHECK(after.x1-before.x1==4);
    CHECK(pc_screenshot("W03_aim_linked.png")); key(ESC); CHECK(main_menu()); return 0;
}
static int w04(void)
{
    struct round {
        unsigned chest;
        const char *grade;
        const char *headline;
        const char *maximum;
        const char *errors[3];
        int points[4][2];
    };
    static const struct round rounds[]={
        {0,"circle_excellent","优秀  2.7 mm","最大分散误差：4.3 mm",
         {"第2点误差：4.3 mm","第3点误差：3.8 mm","第4点误差：2.7 mm"},
         {{400,260},{390,240},{400,240},{390,250}}},
        {1,"chest_good","良好  4.2 mm","最大分散误差：6.4 mm",
         {"第2点误差：4.3 mm","第3点误差：4.1 mm","第4点误差：6.4 mm"},
         {{400,220},{390,240},{408,240},{390,252}}},
        {0,"circle_pass","及格  7.7 mm","最大分散误差：4.3 mm",
         {"第2点误差：3.8 mm","第3点误差：4.3 mm","第4点误差：4.3 mm"},
         {{390,240},{410,240},{400,220},{400,260}}},
        {1,"chest_fail","不及格  8.3 mm","最大分散误差：7.8 mm",
         {"第2点误差：3.5 mm","第3点误差：5.2 mm","第4点误差：7.8 mm"},
         {{405,250},{390,240},{430,240},{410,210}}},
    };
    for(unsigned i=0;i<sizeof(rounds)/sizeof(rounds[0]);i++) {
        const struct round *run=&rounds[i];
        click(400,197+run->chest*70); CHECK(has("第1/4点"));
        lv_obj_t *target=lv_obj_get_child(lv_scr_act(),-1);
        CHECK(lv_obj_get_width(target)==(run->chest?300:78)&&
              lv_obj_get_height(target)==(run->chest?300:78));
        pc_refresh();
        if(run->chest) {
            CHECK(pc_pixel(0,0)==0x161c26);
        } else {
            CHECK(pc_pixel(0,0)==0xffffff); CHECK(pc_pixel(400,240)==0);
            CHECK(pc_pixel(400,199)==0xffffff);
        }
        if(i<2) {
            char name[64]; snprintf(name,sizeof(name),"W04_%s_collect.png",run->chest?"chest":"circle");
            CHECK(pc_screenshot(name));
        }
        for(unsigned j=0;j<4;j++) {
            click(run->points[j][0],run->points[j][1]); pc_advance(130); key(O);
            if(j<3) {
                char expected[32]; snprintf(expected,sizeof(expected),"第%u/4点",j+2);
                CHECK(has(expected)&&!label("校准结果"));
            }
        }
        CHECK(has("已显示保存点")); CHECK(label("1")&&label("2")&&label("3")&&label("4"));
        pc_refresh(); CHECK(pc_pixel(0,0)==(run->chest?0x161c26:0xffffff));
        if(i<2) {
            char name[64]; snprintf(name,sizeof(name),"W04_%s_points.png",run->chest?"chest":"circle");
            CHECK(pc_screenshot(name));
        }
        key(O); CHECK(label("校准结果")); CHECK(label(run->headline));
        CHECK(label(run->maximum));
        for(unsigned j=0;j<3;j++) CHECK(label(run->errors[j]));
        CHECK(label("O重置   ESC"));
        lv_obj_t *headline=label(run->headline);
        lv_area_t text_bounds=bounds(headline);
        CHECK(lv_obj_get_style_text_font(headline,0)==app_assets_score_font());
        CHECK(text_bounds.x1==56&&text_bounds.y1==92&&text_bounds.x2<800&&text_bounds.y2<480);
        pc_refresh(); CHECK(pc_pixel(0,0)==(run->chest?0x111820:0xffffff));
        char name[80]; snprintf(name,sizeof(name),"W04_%s_result.png",run->grade);
        CHECK(pc_screenshot(name));
        key(O); CHECK(has("第1/4点"));
        if(!i) {
            click(1,1); pc_refresh(); lv_area_t a=bounds(lv_obj_get_child(lv_scr_act(),-1));
            CHECK(a.x1==0&&a.y1==0&&a.x2==77&&a.y2==77);
        }
        key(ESC); CHECK(main_menu());
    }
    return 0;
}
static int w05(void)
{
    static const uint32_t begin[3]={0,83000,156000};
    static const uint32_t durations[3]={30000,20000,20000};
    static const char *light_assets[]={APP_ASSET_REVEAL_HALF,APP_ASSET_REVEAL_CHEST,APP_ASSET_REVEAL_HEAD};
    for(unsigned mode=0;mode<2;mode++) {
        STEP(enter_reveal(mode)); pc_advance(5000); CHECK(label("向第一地段前进"));
        key(O); uint64_t start=pc_now(); CHECK(label("30"));
        lv_area_t large=bounds(label("30")); CHECK(large.y2-large.y1>100);
        if(mode==0) CHECK(pc_screenshot("W05_countdown.png"));
        for(unsigned stage=0;stage<3;stage++) {
            if(stage) {
                at(start,begin[stage]-3000+21);
                CHECK(label(stage==1?"向2号地线前进":"向3号地线前进"));
                at(start,begin[stage]+21); CHECK(label("20"));
            }
            at(start,begin[stage]+durations[stage]-1021); CHECK(label("2"));
            at(start,begin[stage]+durations[stage]-1000+21); CHECK(label("1"));
            at(start,begin[stage]+durations[stage]-1); CHECK(label("1"));
            const char *asset=mode?light_assets[stage]:APP_ASSET_REVEAL_HALF;
            uint32_t show=begin[stage]+durations[stage];
            for(unsigned cycle=0;cycle<5;cycle++) {
                at(start,show+cycle*10000+21);
                if(cycle%2) {
                    CHECK(!image(NULL)&&black());
                    if(mode&&stage==1&&cycle==1) CHECK(pc_screenshot("W05_black.png"));
                } else {
                    lv_obj_t *shown=image(asset);
                    CHECK(shown&&image_content(shown)&&reveal_fullscreen_image(shown));
                    if(cycle==0) {
                        char name[64]; snprintf(name,sizeof(name),"W05_%s_stage%u.png",mode?"light":"step",stage+1);
                        CHECK(pc_screenshot(name));
                    }
                }
                at(start,show+(cycle+1)*10000-21);
                CHECK(cycle%2 ? black() : image(asset)!=NULL);
            }
        }
        at(start,226021); CHECK(label("结束"));
        CHECK(pc_screenshot(mode?"W05_light_end.png":"W05_step_end.png"));
        at(start,228979); CHECK(label("结束")); at(start,229021); CHECK(reveal_menu());
        key(ESC); CHECK(main_menu());
    }
    return 0;
}
static int w06(void)
{
    int first[4][2];
    bool left_seen=false,right_seen=false,different=false;
    for(unsigned run=0;run<2;run++) {
        if(run) pc_seed(1);
        STEP(enter_reveal(2)); key(O); uint64_t start=pc_now();
        for(unsigned i=0;i<7;i++) {
            at(start,i*3000+30);
            if(i%2) CHECK(black()&&!image(NULL));
            else {
                lv_obj_t *obj=image(APP_ASSET_REVEAL_PORTRAIT);
                CHECK(obj&&image_content(obj)&&!image(APP_ASSET_REVEAL_HEAD));
                CHECK(lv_obj_get_width(obj)==52&&lv_obj_get_height(obj)==104);
                CHECK(lv_image_get_inner_align(obj)==LV_IMAGE_ALIGN_STRETCH);
                lv_area_t a=bounds(obj);
                CHECK(a.x2-a.x1+1==52&&a.y2-a.y1+1==104);
                CHECK(a.y1>=88&&a.y2<800);
                bool left=a.x1>=16&&a.x2<240;
                bool right=a.x1>=256&&a.x2<480;
                CHECK(left||right);
                left_seen=left_seen||left; right_seen=right_seen||right;
                unsigned n=i/2;
                if(run==0) {
                    if(n&&(a.x1!=first[0][0]||a.y1!=first[0][1])) different=true;
                    first[n][0]=a.x1; first[n][1]=a.y1;
                    printf("PORTRAIT %u x=%d y=%d size=52x104\n",n+1,a.x1,a.y1);
                    char name[64]; snprintf(name,sizeof(name),"W06_portrait_%u.png",n+1);
                    CHECK(pc_screenshot(name));
                } else {
                    CHECK(a.x1==first[n][0]&&a.y1==first[n][1]);
                }
            }
            if(i<6) { at(start,(i+1)*3000-40); CHECK(i%2?black():image(APP_ASSET_REVEAL_PORTRAIT)!=NULL); }
        }
        if(run==0) {
            CHECK(left_seen&&right_seen&&different);
            at(start,21030); CHECK(label("结束"));
            CHECK(pc_screenshot("W06_end.png"));
            at(start,23960); CHECK(label("结束")); at(start,24040); CHECK(reveal_menu());
            if(pc_window_visible()) { key(ESC); CHECK(main_menu()); return 0; }
            key(ESC); CHECK(main_menu());
        } else {
            at(start,21030); CHECK(label("结束"));
            at(start,23960); CHECK(label("结束")); at(start,24040); CHECK(reveal_menu());
        }
    }
    key(ESC); CHECK(main_menu()); return 0;
}
static int w07(void)
{
    for(unsigned mode=0;mode<2;mode++) {
        STEP(enter_motion(mode)); key(O); uint64_t start=pc_now();
        for(unsigned pass=0;pass<5;pass++) {
            uint32_t offset=pass*8000;
            at(start,offset+21); CHECK(has("移动中")&&image(APP_ASSET_MOTION_RUNNER));
            lv_area_t a=bounds(image(APP_ASSET_MOTION_RUNNER));
            CHECK(pass<3?a.x1<20:a.x1>700);
            at(start,offset+2000); CHECK(image(APP_ASSET_MOTION_RUNNER));
            lv_area_t mid=bounds(image(APP_ASSET_MOTION_RUNNER));
            CHECK(abs((mid.x1+mid.x2)/2-400)<10);
            if(mode==0&&pass==0) CHECK(pc_screenshot("W07_moving.png"));
            at(start,offset+3979); CHECK(has("移动中"));
            if(pass<4) {
                at(start,offset+4021); CHECK(has("趟间空档")&&!image(NULL));
                if(mode==0&&pass==0) CHECK(pc_screenshot("W07_gap.png"));
                at(start,offset+7979); CHECK(has("趟间空档"));
            }
        }
        at(start,36021); CHECK(label("本轮结束"));
        if(mode) CHECK(has("考试结果")&&has("总射击次数    0"));
        else CHECK(has("训练结果")&&has("本轮结果    脱靶"));
        CHECK(pc_screenshot(mode?"W07_exam_result.png":"W07_training_result.png"));
        STEP(back_to_main());
    }
    return 0;
}
static int w08(void)
{
    STEP(enter_motion(0)); key(O); uint64_t start=pc_now();
    at(start,2000); key(O); CHECK(has("已暂停")&&label("O 继续"));
    lv_area_t frozen=bounds(image(APP_ASSET_MOTION_RUNNER)); CHECK(pc_screenshot("W08_paused.png"));
    at(start,3999); lv_area_t still=bounds(image(APP_ASSET_MOTION_RUNNER));
    CHECK(still.x1==frozen.x1&&still.y1==frozen.y1);
    at(start,4000); key(O); CHECK(has("移动中"));
    at(start,4100); key(O); CHECK(has("移动中")&&label("本趟已暂停"));
    at(start,37979); CHECK(has("移动中")); at(start,38021); CHECK(has("训练结果"));
    CHECK(has("第1趟    命中")&&has("第2趟    脱靶")&&has("第5趟    脱靶"));
    CHECK(has("本轮结果    有效命中"));
    CHECK(pc_screenshot("W08_training_score.png")); STEP(back_to_main()); return 0;
}
static int w09(void)
{
    STEP(enter_motion(1)); key(O); uint64_t start=pc_now();
    for(unsigned i=0;i<4;i++) {
        at(start,i*8000+4100); key(O); click(400,450);
        at(start,i*8000+7900);
        if(i==3) {
            CHECK(has("已射 0")&&has("命中 0")&&has("脱靶 0"));
            CHECK(label("空档中 · 不计入"));
            CHECK(pc_screenshot("W09_exam_gap_feedback.png"));
        }
        pc_key_down(O); at(start,(i+1)*8000+100); pc_key_up();
    }
    at(start,36021); CHECK(has("总射击次数    0")&&has("命中发数    0")&&has("脱靶发数    0"));
    CHECK(pc_screenshot("W09_gap_score_zero.png"));
    key(O); CHECK(label("准备开始")); key(O); start=pc_now();
    at(start,100); CHECK(has("已射 0")&&label("O 确认 · 命中 0 · 脱靶 0"));
    const uint32_t times[]={1000,2000,3000,9000,10000,17000,18000,33000};
    char previous[48]="O 确认 · 命中 0 · 脱靶 0";
    for(unsigned i=0;i<8;i++) {
        at(start,times[i]); if(i%2) click(400,450); else key(O);
        char shots[24]; snprintf(shots,sizeof(shots),"已射 %u",i+1);
        CHECK(has(shots));
        lv_obj_t *feedback=find_label(lv_scr_act(),"O 确认 · 命中 ",false);
        CHECK(feedback&&strncmp(lv_label_get_text(feedback),previous,sizeof(previous))!=0);
        snprintf(previous,sizeof(previous),"%s",lv_label_get_text(feedback));
    }
    CHECK(has("已射 8")&&label("O 确认 · 命中 3 · 脱靶 5"));
    CHECK(pc_screenshot("W09_exam_live_feedback.png"));
    at(start,36021); CHECK(has("总射击次数    8")&&has("命中发数    3")&&has("脱靶发数    5"));
    CHECK(pc_screenshot("W09_exam_score.png"));
    key(O); CHECK(label("准备开始")); key(O); start=pc_now();
    at(start,36021); CHECK(has("总射击次数    0")&&has("命中发数    0"));
    key(O); CHECK(label("准备开始")); key(O); start=pc_now();
    const uint32_t marker_times[]={1783,2065,2087,2171};
    for(unsigned i=0;i<sizeof(marker_times)/sizeof(marker_times[0]);i++) {
        at(start,marker_times[i]); key(O);
        if(i==1) CHECK(pc_screenshot("W09_marker_overlap_hit.png"));
    }
    CHECK(has("已射 4")&&label("O 确认 · 命中 2 · 脱靶 2"));
    CHECK(pc_screenshot("W09_marker_visual_alignment.png"));
    STEP(back_to_main()); return 0;
}
static int w10(void)
{
    STEP(enter_reveal(2)); key(O); uint64_t start=pc_now();
    at(start,21021); CHECK(label("结束")); key(ESC); CHECK(reveal_menu());
    key(ESC); CHECK(main_menu()); at(start,25000); CHECK(main_menu());
    STEP(enter_motion(0)); key(O); start=pc_now();
    at(start,2000); pc_key_down(O); CHECK(has("已暂停"));
    at(start,4000); pc_key_down(O); CHECK(has("已暂停")); pc_key_up();
    key(O); CHECK(has("移动中"));
    at(start,38021); CHECK(has("训练结果"));
    pc_key_down(O); CHECK(label("准备开始")); pc_advance(1000); pc_key_down(O);
    CHECK(label("准备开始")); pc_key_up();
    key(O); CHECK(has("移动中")); key(ESC); CHECK(motion_menu()); key(ESC); CHECK(main_menu());
    pc_advance(40000); CHECK(main_menu());
    STEP(enter_motion(1)); key(O); pc_advance(1000);
    pc_key_down(O); click(710,30); CHECK(motion_menu());
    pc_key_down(O); CHECK(motion_menu()); pc_key_up(); pc_advance(40000);
    CHECK(motion_menu()); key(ESC); CHECK(main_menu());
    CHECK(pc_screenshot("W10_no_stale_callback.png"));
    return 0;
}
static int lifecycle_cycle(unsigned i)
{
    CHECK(main_menu()); click(400,127+(i%3)*70); CHECK(!main_menu()); key(ESC); CHECK(main_menu());
    if(i%2) { STEP(enter_motion(i%4==1?0:1)); key(O); pc_advance(1000); }
    else { STEP(enter_reveal(i%3)); key(O); pc_advance(1000); }
    STEP(back_to_main()); return 0;
}
static int w11(void)
{
    for(unsigned i=0;i<6;i++) STEP(lifecycle_cycle(i));
    lv_mem_monitor_t initial, mid, end;
    lv_mem_monitor(&initial); unsigned objects=pc_object_count(), timers=pc_timer_count();
    for(unsigned i=0;i<20;i++) {
        STEP(lifecycle_cycle(i)); CHECK(pc_object_count()==objects);
        CHECK(pc_timer_count()==timers);
        if(i==9) lv_mem_monitor(&mid);
    }
    lv_mem_monitor(&end);
    printf("MEM total=%lu free_start=%lu free_mid=%lu free_end=%lu objects=%u timers=%u\n",
           (unsigned long)initial.total_size,(unsigned long)initial.free_size,
           (unsigned long)mid.free_size,(unsigned long)end.free_size,objects,timers);
    CHECK(end.free_size+16384>=mid.free_size);
    CHECK(pc_screenshot("W11_after_20_cycles.png")); return 0;
}
static int w12(void)
{
    click(400,337); CHECK(motion_menu()); click(400,154);
    CHECK(label("跑步素材读取失败，可返回")); CHECK(pc_screenshot("W12_missing_motion.png"));
    key(ESC); CHECK(motion_menu()); key(ESC); CHECK(main_menu());
    click(400,407); CHECK(reveal_menu()); click_logical(240,398);
    CHECK(label("素材读取失败，可返回")); CHECK(pc_screenshot("W12_missing_reveal.png"));
    key(ESC); CHECK(reveal_menu()); key(ESC); CHECK(main_menu()); return 0;
}
static int w12_normal(void)
{
    STEP(enter_motion(0)); key(O); pc_advance(2000); CHECK(image(APP_ASSET_MOTION_RUNNER));
    STEP(back_to_main()); STEP(enter_reveal(1)); key(O); pc_advance(30021);
    CHECK(image(APP_ASSET_REVEAL_HALF)); CHECK(pc_screenshot("W12_normal_resources.png"));
    STEP(back_to_main()); return 0;
}
static int w13(void)
{
    click(400,267);
    CHECK(has("第1/4点"));
    lv_obj_t *target=lv_obj_get_child(lv_scr_act(),-1);
    lv_area_t start=bounds(target);
    int32_t last_x=start.x1,last_y=start.y1;
    int32_t max_step=0;
    unsigned moved_frames=0;

    pc_key_down(RIGHT);
    for(unsigned i=0;i<20;i++) {
        pc_advance_polled(15);
        lv_area_t now=bounds(target);
        int32_t dx=abs(now.x1-last_x);
        int32_t dy=abs(now.y1-last_y);
        int32_t step=dx>dy?dx:dy;
        if(step>0) moved_frames++;
        if(step>max_step) max_step=step;
        printf("TRACE W13 held x=%d y=%d dx=%d dy=%d\n",now.x1,now.y1,dx,dy);
        last_x=now.x1;
        last_y=now.y1;
    }
    pc_key_up();
    pc_advance_polled(60);
    lv_area_t settled=bounds(target);
    printf("TRACE W13 settle x=%d y=%d moved_frames=%u max_step=%d\n",
           settled.x1,settled.y1,moved_frames,max_step);
    CHECK(max_step<=6);
    CHECK(moved_frames>=8);
    CHECK(settled.x1>=310&&settled.x1<=316&&settled.y1==90);

    pc_pointer(200,200,true);
    pc_pointer(200,200,false);
    pc_advance_polled(60);
    lv_area_t touched=bounds(target);
    printf("TRACE W13 touch x=%d y=%d\n",touched.x1,touched.y1);
    CHECK(touched.x1==50&&touched.y1==50);
    CHECK(pc_screenshot("W13_chest_calibration_direct.png"));
    return 0;
}
int pc_run_test(const char *id)
{
    struct { const char *id; int (*run)(void); } cases[]={
        {"W01",w01},{"W02",w02},{"W03",w03},{"W04",w04},{"W05",w05},{"W06",w06},
        {"W06R",w06},{"W07",w07},{"W08",w08},{"W09",w09},{"W10",w10},{"W11",w11},
        {"W12",w12},{"W12N",w12_normal},{"W13",w13}
    };
    for(unsigned i=0;i<sizeof(cases)/sizeof(cases[0]);i++) {
        if(strcmp(id,cases[i].id)) continue;
        uint32_t seed=(!strcmp(id,"W06")||!strcmp(id,"W06R"))?1:12345;
        printf("TEST %s seed=%u\n",id,seed); pc_seed(seed);
        uint64_t before=pc_flush_count(), started=pc_now();
        int result=cases[i].run();
        printf("RENDER elapsed_ms=%llu flushes=%llu\n",(unsigned long long)(pc_now()-started),
               (unsigned long long)(pc_flush_count()-before));
        if(result) pc_screenshot("failed.png");
        printf("RESULT %s %s\n",id,result?"FAIL":"PASS");
        return result;
    }
    fprintf(stderr,"Unknown test %s\n",id); return 2;
}
