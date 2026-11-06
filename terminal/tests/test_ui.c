/* Headless integration test of the actual views and terminal framebuffer.
 * Including these units keeps their private state private in release builds. */
#define NERDLE_UI_TEST
#include "../app.c"
#include "../term.c"
#include <assert.h>

static int checks;
static const char *context;
static void size_to(int w, int h) {
    SW = w; SH = h;
    g_scr = realloc(g_scr, sizeof(cell_t) * (size_t)w * h);
    g_prev = realloc(g_prev, sizeof(cell_t) * (size_t)w * h);
    assert(g_scr && g_prev);
}
static void verify(void) {
    g_clipped_writes = 0;
    draw();
    if (g_clipped_writes) {
        fprintf(stderr,"%s: %dx%d screen=%d tiles=%d color=%d clipped=%d\n", context,SW,SH,g_screen,g_set.tiles,g_color_mode,g_clipped_writes);
        abort();
    }
    for (int i = 0; i < g_nhits; i++) {
        hit_t *a = &g_hits[i];
        assert(a->x >= 0 && a->y >= ui_header_h() && a->x + a->w <= SW && a->y + a->h <= ui_bottom());
        for (int j = i + 1; j < g_nhits; j++) {
            hit_t *b = &g_hits[j];
            assert(!(a->x < b->x + b->w && b->x < a->x + a->w && a->y < b->y + b->h && b->y < a->y + a->h));
        }
    }
    checks++;
}
static int find_text(int y, const char *text) {
    for(int x=0;x<SW;x++) {
        const char *p=text;int col=x,match=1;
        while(*p) {
            const char *start=p;uint32_t cp=utf8_next(&p);int w=cp_width(cp);
            if(col>=SW || g_scr[y*SW+col].len!=(int)(p-start) || memcmp(g_scr[y*SW+col].s,start,(size_t)(p-start))) {match=0;break;}
            col+=w;
        }
        if(match)return x;
    }
    return -1;
}
static uint32_t preview_color(uint32_t rgb) {
    if (rgb == C_DEFAULT) return rgb;
    if (g_color_mode == COLOR_16) return ansi16[rgb_to_16(rgb)];
    if (g_color_mode != COLOR_256) return rgb;
    int index = rgb_to_256(rgb);
    if (index >= 232) { unsigned v = 8 + (unsigned)(index - 232) * 10; return v * 0x010101u; }
    static const int levels[] = {0,95,135,175,215,255};
    index -= 16;
    return (uint32_t)(levels[index/36]<<16 | levels[(index/6)%6]<<8 | levels[index%6]);
}
static void snapshot(const char *name) {
    const char *dir=getenv("NERDLE_UI_SNAPSHOTS");if(!dir)return;
    char path[1024];snprintf(path,sizeof path,"%s/%s.tsv",dir,name);FILE *f=fopen(path,"w");assert(f);
    fprintf(f,"%d\t%d\n",SW,SH);
    for(int y=0;y<SH;y++)for(int x=0;x<SW;x++) {
        cell_t *c=&g_scr[y*SW+x];if(!c->w)continue;
        fprintf(f,"%d\t%d\t%d\t%u\t%u\t%d\t%.*s\n",x,y,c->w,preview_color(c->fg),preview_color(c->bg),c->attr,c->len,c->s);
    }
    fclose(f);
}
static void inspect(const char *name, int w, int h, int screen) {
    context=name;size_to(w,h);g_screen=screen;verify();snapshot(name);
}
int main(void) {
    int year,month,day;
    assert(parse_date("2024-02-29",&year,&month,&day));
    assert(parse_date("2000-02-29",&year,&month,&day));
    assert(!parse_date("2100-02-29",&year,&month,&day));
    assert(!parse_date("2026-02-29",&year,&month,&day));
    assert(!parse_date("2026-11-31",&year,&month,&day));
    assert(!parse_date("2026-11-03junk",&year,&month,&day));
    data_init("./nerdle");g_set.strategy=NB_STRAT_EXPECTED;g_set.commutative=1;
    size_to(120,40);custom_done("12+35-7=40");assert(C.len==10);
    uint32_t answer=C.answer;
    start_game(10,answer,"10 格 · 每日一题");
    // Bracketed paste edits a draft without submitting or activating shortcuts.
    dispatch(K_PASTE_BEGIN);
    const char *paste="12+35-7=40\np";
    for(const char *p=paste;*p;p++) dispatch(*p=='\n'?K_ENTER:*p);
    dispatch(K_PASTE_END);
    assert(G.in_len==10&&G.g.rows==0&&g_screen==SCR_GAME);
    dispatch(K_CLEAR);assert(G.in_len==0);
    open_input("输入分享码","",SCR_MENU,share_done);
    key_input('N');key_input('B');key_input(K_CLEAR);assert(!g_in.text[0]);
    demo_start(10,answer);demo_step();D.reveal_start=term_now_ms()-2000;
    assist_start(10);
    g_stats.played=42;g_stats.won=37;g_stats.streak=6;g_stats.best_streak=8;
    g_stats.dist[0]=5;g_stats.dist[2]=4;g_stats.dist[3]=23;g_stats.dist[4]=9;g_stats.dist[5]=1;
    for(int st=0;st<NB_STRAT_COUNT;st++) {
        B.have[st]=st<7;B.res[st].avg=3.25+st*0.01;B.res[st].worst=5;B.res[st].fails=st==0?2:0;
        B.res[st].ms_per_game=1.25+st*0.5;B.res[st].hist[2]=15;B.res[st].hist[3]=245;B.res[st].hist[4]=230;B.res[st].hist[5]=10;
    }
    const int sizes[][2]={{44,24},{63,24},{80,24},{80,30},{80,40},{100,30},{116,32},{120,40},{140,40},{204,60}};
    const int modes[]={COLOR_TRUE,COLOR_256,COLOR_16,COLOR_NONE};
    for(int mode=0;mode<4;mode++)for(int tile=0;tile<3;tile++)for(int sz=0;sz<10;sz++) {
        g_set.color_mode=modes[mode];g_set.tiles=tile;g_set.ascii=mode==2;apply_color();
        size_to(sizes[sz][0],sizes[sz][1]);
        int screens[]={SCR_MENU,SCR_GAME,SCR_DEMO,SCR_ASSIST,SCR_SETTINGS,SCR_STATS,SCR_HELP,SCR_CUSTOM,SCR_BENCH};
        for(int i=0;i<9;i++){context="view matrix";g_screen=screens[i];verify();}
        open_input("自定义出题","输入 5–10 字符等式，如 12+35-7=40",SCR_MENU,custom_done);context="input";verify();
        for(int pick=0;pick<4;pick++){open_pick(pick);context="picker";verify();}
        D.panel=1;g_screen=SCR_DEMO;context="demo analysis";verify();D.panel=0;
        A.panel=1;g_screen=SCR_ASSIST;context="assist analysis";verify();A.panel=0;
        A.stage=1;g_screen=SCR_ASSIST;context="assist colors";verify();A.stage=0;
        B.running=1;B.current=4;g_screen=SCR_BENCH;context="bench progress";verify();B.running=0;B.current=-1;
        G.g.state=NB_WON;g_screen=SCR_GAME;context="game result";verify();G.g.state=NB_PLAYING;
    }
    g_set.tiles=0;g_set.ascii=0;g_set.color_mode=COLOR_TRUE;apply_color();size_to(120,40);
    // Menu cards have equal outer padding around their centered label group.
    g_screen=SCR_MENU;context="card padding";verify();
    for(int i=0;i<g_nhits;i++)if(g_hits[i].key&K_ITEM) {
        hit_t *h=&g_hits[i];assert(h->h==5);
        assert(g_scr[h->y*SW+h->x+h->w/2].s[0]==' '); // equal outer padding
        char label[96];snprintf(label,sizeof label,"%d  %s",i+1,MENU[i].label);
        int x=find_text(h->y+1,label);assert(x>=h->x+2);
        assert(abs((x-h->x)*2+text_width(label)-h->w)<=1);
    }
    open_pick(PICK_TOOLS);context="picker baselines";verify();
    int label_x=-1;
    for(int i=0;i<g_nhits;i++) {
        hit_t *h=&g_hits[i];assert(h->h==3);
        int x=find_text(h->y+1,P.items[i]);assert(x>=h->x+4);
        if(label_x<0)label_x=x;else assert(x==label_x);
    }
    // Header/value right edges remain identical with Chinese labels and Unicode minus/divide.
    screen_clear(canvas_bg());draw_suggestions(2,2,64,20,D.d,D.sug[0],D.nsug[0],D.guess[0]);
    char number[64];snprintf(number,sizeof number,"%.3f",D.sug[0][0].stats.expected_guesses);
    int head=find_text(3,"期望步数"),value=find_text(6,number);assert(head>=0&&value>=0);
    assert(head+text_width("期望步数")==value+text_width(number));
    // Clicking a feedback tile actually changes that tile and moves the cursor there.
    size_to(80,24);A.stage=1;memset(A.cur,NB_BLACK,sizeof A.cur);g_screen=SCR_ASSIST;context="feedback mouse";verify();
    hit_t selected={0};for(int i=0;i<g_nhits;i++)if(g_hits[i].key==(K_ITEM|2))selected=g_hits[i];assert(selected.w);
    dispatch(K_MOUSE|((selected.y+selected.h/2)<<12)|(selected.x+selected.w/2));
    assert(A.cursor==2&&A.cur[2]==NB_PURPLE);A.stage=0;
    // Long content remains accessible in the smallest supported viewport.
    size_to(44,24);g_screen=SCR_HELP;dispatch(K_END);context="help end";verify();assert(g_help_scroll>0);
    g_screen=SCR_BENCH;dispatch(K_END);context="bench end";verify();assert(g_bench_scroll>0);
    // Full feedback histories show the latest submitted rows, including row 10.
    A.rows=NB_MAX_ROWS;for(int row=0;row<A.rows;row++)memcpy(A.guess[row],C.syms,10);
    g_screen=SCR_ASSIST;context="full history";verify();A.rows=0;
    // Existing class/difficulty and custom/share behavior remain available.
    uint8_t syms[NB_MAX_LEN];int len=0;assert(nb_share_decode(C.code,syms,&len)==NB_OK&&len==10&&!memcmp(syms,C.syms,10));
    start_random(10,NB_DIFF_HARD);assert(nb_difficulty(G.g.answer,10)==NB_DIFF_HARD);
    G.g.state=NB_LOST;G.reveal_row=-1;key_game('n');assert(G.difficulty==NB_DIFF_HARD);
    // Assistant rejects illegal equations and contradictory feedback transactionally.
    assist_start(5);uint32_t total=A.ncand;
    key_assist(K_CLEAR);assert(!A.in_len);
    nb_parse_syms("1+2=4",A.in,5);A.in_len=5;key_assist(K_ENTER);assert(!A.stage&&!A.rows);
    nb_parse_syms("1+2=3",A.in,5);key_assist(K_ENTER);assert(A.stage==1);
    memset(A.cur,NB_BLACK,5);key_assist(K_ENTER);
    assert(A.rows==0&&A.stage==1&&A.ncand==total&&A.in_len==5);
    uint8_t actual[5];nb_parse_syms("2+2=4",actual,5);
    nb_fb_decode(nb_feedback(A.in,actual,5),5,A.cur);uint8_t accepted[5];memcpy(accepted,A.cur,5);
    key_assist(K_ENTER);assert(A.rows==1&&!A.stage&&A.ncand>0&&!A.solved);
    g_set.commutative=0;key_assist('u');
    assert(A.rows==0&&A.stage==1&&A.commutative==1&&A.ncand==total&&!memcmp(A.cur,accepted,5));
    key_assist(K_ESC);assert(A.stage==0);key_assist(K_ENTER);
    memset(A.cur,NB_GREEN,5);key_assist(K_ENTER);assert(A.solved&&A.rows==1&&A.pick==UINT32_MAX);
    key_assist(K_ENTER);assert(A.rows==1);key_assist('u');assert(!A.solved&&A.stage==1&&A.rows==0);
    key_assist('n');assert(!A.rows&&!A.solved&&!A.stage&&A.commutative==0);
    g_set.commutative=1;assist_start(10);
    // 256-color conversion must preserve each exact palette value and neutral grays.
    static const int levels[]={0,95,135,175,215,255};
    for(int r=0;r<6;r++)for(int g=0;g<6;g++)for(int b=0;b<6;b++) {
        uint32_t c=(uint32_t)(levels[r]<<16|levels[g]<<8|levels[b]);int i=rgb_to_256(c);
        assert(i==16+36*r+6*g+b);
    }
    for(int i=0;i<24;i++){uint32_t v=(uint32_t)(8+i*10);assert(rgb_to_256(v*0x010101u)==232+i);}
    assert(rgb_to_256(COL_GREEN)!=rgb_to_256(COL_PURPLE));
    assert(rgb_to_256(COL_PURPLE)!=rgb_to_256(COL_ABSENT));
    g_color_mode=COLOR_16;assert(rgb_to_16(tile_bg(T_GREEN))!=rgb_to_16(tile_bg(T_PURPLE)));
    // Preview files come from the real framebuffer, including 256-color quantization.
    g_set.tiles=0;g_set.ascii=0;g_set.color_mode=COLOR_256;apply_color();
    G.active=1;inspect("menu",140,48,SCR_MENU);
    open_pick(PICK_TOOLS);inspect("tools",120,40,SCR_PICK);
    open_pick(PICK_DIFF);inspect("difficulty",120,40,SCR_PICK);
    inspect("demo",160,48,SCR_DEMO);D.panel=1;inspect("demo-compact-analysis",80,24,SCR_DEMO);D.panel=0;
    inspect("assist",160,48,SCR_ASSIST);A.stage=1;inspect("assist-colors",120,40,SCR_ASSIST);A.stage=0;
    inspect("settings",120,40,SCR_SETTINGS);inspect("stats",120,40,SCR_STATS);
    inspect("bench",140,40,SCR_BENCH);inspect("bench-compact",44,24,SCR_BENCH);
    g_help_scroll=0;inspect("help",120,40,SCR_HELP);
    open_input("自定义出题","输入 5–10 字符等式，如 12+35-7=40",SCR_MENU,custom_done);snprintf(g_in.text,sizeof g_in.text,"12+35-7=41");msg(COL_WARN,"等式不成立");inspect("input",120,40,SCR_INPUT);g_msg[0]=0;
    inspect("custom",120,40,SCR_CUSTOM);inspect("custom-compact",44,24,SCR_CUSTOM);
    start_game(10,answer,"10 格 · 随机");inspect("game",140,48,SCR_GAME);inspect("game-large",204,60,SCR_GAME);inspect("game-compact",80,24,SCR_GAME);
    nb_fb fb;uint8_t guess[10];nb_parse_syms("56+4-31=29",guess,10);nb_game_guess(&G.g,guess,&fb);G.in_len=4;memcpy(G.in,C.syms,4);
    inspect("game-feedback",140,48,SCR_GAME);
    nb_game_guess(&G.g,C.syms,&fb);inspect("result",140,48,SCR_GAME);
    game_free_solver();demo_reset();nb_solver_free(A.s);data_free();free(g_scr);free(g_prev);
    printf("PASS: %d headless UI layouts, symmetric cards, aligned Unicode tables, click targets, scrolling, histories, 256-color palette\n",checks);
    return 0;
}
