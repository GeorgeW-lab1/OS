/* Exercise the actual editf.c logic on a host; no emulated port IO. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "../comp.h"
static char fake_disk[500*1024+1];
static unsigned fake_size;
static int mock_kfstat(const char* name, unsigned* size) { (void)name; *size=fake_size; return DISK_OK; }
static int mock_kfread(const char* name, void* b, unsigned cap) {
    (void)name; if (fake_size>cap) return DISK_ERR_TOOBIG;
    memcpy(b,fake_disk,fake_size); return (int)fake_size;
}
static int mock_kfwrite(const char* name, const void* b, unsigned n) {
    (void)name; if (n>sizeof(fake_disk)) return DISK_ERR_TOOBIG;
    memcpy(fake_disk,b,n); fake_size=n; return DISK_OK;
}
#define kfstat mock_kfstat
#define kfread mock_kfread
#define kfwrite mock_kfwrite
#define _start editor_guest_start
#include "../editf.c"
#undef _start
#define CHECK(x) do { if (!(x)) { fprintf(stderr,"FAIL %d: %s\n",__LINE__,#x); return 1; } } while(0)
static int check_cursor(void) {
    int line=0,col=0;
    for(int i=0;i<s_cursor;i++) {
        if(text_at(i)=='\n') { ++line; col=0; } else ++col;
    }
    return line==s_cursor_line && col==s_cursor_col;
}
static int check_view(void) {
    int pos=0,line=0;
    while(line<s_scroll_line && pos<s_text_len) if(text_at(pos++)=='\n') ++line;
    for(int r=0;r<s_view_count;r++) {
        if(s_view_start[r]!=pos) return 0;
        while(pos<s_text_len && text_at(pos)!='\n') ++pos;
        if(s_view_end[r]!=pos) return 0;
        if(pos==s_text_len) return r==s_view_count-1;
        ++pos;
    }
    return 1;
}
int main(void) {
    strcpy(s_filename.buf,"big.txt"); s_filename.len=7;
    editor_new();
    for(int i=0;i<EDITOR_MAX;i++) editor_insert_char(i%101==100?'\n':'x');
    CHECK(s_text_len==512000);
    editor_insert_char('Y'); CHECK(s_text_len==512000);
    CHECK(check_cursor());
    editor_save(); CHECK(fake_size==512000);
    for(unsigned i=0;i<fake_size;i++) CHECK(fake_disk[i]==(i%101==100?'\n':'x'));
    editor_new(); editor_open(); CHECK(s_text_len==512000 && s_cursor==0);
    CHECK(check_cursor());
    set_cursor(100); editor_delete_forward(); CHECK(s_text_len==511999);
    editor_insert_char('Z'); CHECK(s_text_len==512000 && text_at(100)=='Z');
    CHECK(check_cursor());
    editor_save(); CHECK(fake_disk[100]=='Z');
    fake_size=512001; editor_open();
    CHECK(s_text_len==512000 && text_at(100)=='Z');
    /* random small edits and navigation against a flat reference */
    editor_new(); static char ref[10000]; int n=0; srand(3);
    for(int t=0;t<6000;t++) {
        int op=rand()%7;
        if(op==0 || op==1) {
            char c=op==0?'\n':(char)('a'+rand()%26);
            int at=s_cursor;
            memmove(ref+at+1,ref+at,n-at); ref[at]=c; n++;
            editor_insert_char(c);
        } else if(op==2 && s_cursor>0) {
            int at=s_cursor-1; memmove(ref+at,ref+at+1,n-at-1); n--;
            editor_backspace();
        } else if(op==3 && s_cursor<n) {
            int at=s_cursor; memmove(ref+at,ref+at+1,n-at-1); n--;
            editor_delete_forward();
        } else if(op==4) set_cursor(rand()%(n+1));
        else if(op==5) editor_move_up();
        else editor_move_down();
        editor_adjust_scroll(); refresh_view();
        CHECK(check_cursor() && check_view() && n==s_text_len);
        for(int i=0;i<n;i++) CHECK(ref[i]==text_at(i));
    }
    editor_save(); CHECK(fake_size==(unsigned)n && !memcmp(fake_disk,ref,n));
    puts("PASS: 512000-byte capacity, exact-size open/save, oversized rejection, 6000 randomized edits/navigation and visible row cache");
    return 0;
}
