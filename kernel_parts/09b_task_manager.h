#pragma once
static void task_list(TerminalWindow* t) {
    t->console_print("PID   Backend    State     Name\n");
    for(auto& r:g_tasks.records)if(r.pid){
        char b[150];snprintf(b,sizeof b,"%u  %s  %s  %s%s\n",r.pid,task_kind_name(r.kind),task_state_name(r.state),r.name,r.background?" [bg]":"");
        t->console_print(b);
    }
}
static void task_log(TerminalWindow* t,uint32_t pid) {
    TaskRecord* r=g_tasks.find(pid);
    if(!r){t->console_print("Unknown PID.\n");return;}
    if(r->log_lost)t->console_print("[older log bytes overwritten]\n");
    unsigned start=(r->log_head+sizeof r->log-r->log_size)%sizeof r->log;
    char buf[129];unsigned done=0;
    while(done<r->log_size){unsigned n=r->log_size-done;if(n>128)n=128;
        for(unsigned i=0;i<n;i++){char c=r->log[(start+done+i)%sizeof r->log];buf[i]=c?c:' ';}buf[n]=0;
        t->console_print(buf);done+=n;
    }
    t->console_print("\n");
}
class TaskManagerWindow: public BaseAppWindow {
    uint32_t selected=0;unsigned offset=0;
    static constexpr int ROWS=11, TOP=37, ROW=21;
    uint32_t visible[ROWS]={};
    unsigned count=0;
    void refresh(){
        count=0;unsigned seen=0;
        for(auto& t:g_tasks.records)if(t.pid){if(seen++<offset)continue;if(count<ROWS)visible[count++]=t.pid;}
        for(unsigned i=count;i<ROWS;i++)visible[i]=0;
    }
public:
    TaskManagerWindow():BaseAppWindow(65,55,580,352,"Task Manager"){g_task_window_open=true;}
    ~TaskManagerWindow(){g_task_window_open=false;}
    void close()override{is_closed=true;}
    uint32_t bg_color()const override{return 0x17222c;}
    void draw_content(int cx,int cy,int cw,int ch)override{
        refresh();
        draw_string("PID",cx+12,cy+14,0xb6c7d3);draw_string("Backend",cx+104,cy+14,0xb6c7d3);
        draw_string("State",cx+177,cy+14,0xb6c7d3);draw_string("Name",cx+264,cy+14,0xb6c7d3);
        draw_string("Slices",cx+486,cy+14,0xb6c7d3);
        for(unsigned i=0;i<count;i++){
            TaskRecord* t=g_tasks.find(visible[i]);if(!t)continue;int yy=cy+TOP+i*ROW;
            draw_rect_filled(cx+6,yy-3,cw-12,ROW-1,t->pid==selected?0x325575:(i%2?0x21313e:0x1b2935));
            char b[48];snprintf(b,sizeof b,"%u",t->pid);draw_string(b,cx+12,yy+2,0xffffff);
            draw_string(task_kind_name(t->kind),cx+104,yy+2,0xe0e7eb);
            draw_string(task_state_name(t->state),cx+177,yy+2,task_terminal(t->state)?0xda9774:0x8edcb0);
            strncpy(b,t->name,25);b[25]=0;draw_string(b,cx+264,yy+2,0xe0e7eb);
            snprintf(b,sizeof b,"%u",t->dispatches);draw_string(b,cx+486,yy+2,0xc3d2df);
        }
        int yy=cy+ch-45;
        draw_rect_filled(cx+10,yy,78,21,0x334f65);draw_string("Pause",cx+24,yy+6,0xffffff);
        draw_rect_filled(cx+96,yy,78,21,0x334f65);draw_string("Resume",cx+108,yy+6,0xffffff);
        draw_rect_filled(cx+182,yy,78,21,0x963e43);draw_string("End task",cx+189,yy+6,0xffffff);
        draw_rect_filled(cx+270,yy,48,21,0x334f65);draw_string("Up",cx+282,yy+6,0xffffff);
        draw_rect_filled(cx+326,yy,56,21,0x334f65);draw_string("Down",cx+333,yy+6,0xffffff);
        TaskRecord* t=g_tasks.find(selected);char b[70];
        if(t){snprintf(b,sizeof b,"Selected PID %u - %s%s",t->pid,task_state_name(t->state),t->essential?" (protected)":t->locked?" (busy) ":"");draw_string(b,cx+10,cy+ch-16,0xb6c7d3);}
        else draw_string("Select a task to manage it.",cx+10,cy+ch-16,0xb6c7d3);
    }
    void on_click(int rx,int ry)override{
        if(ry>=TOP-3&&ry<TOP-3+ROWS*ROW){unsigned n=(ry-(TOP-3))/ROW;if(n<count)selected=visible[n];}
        else if(ry>=h-APP_TITLEBAR_H-45&&ry<h-APP_TITLEBAR_H-24){
            if(rx>=10&&rx<88)g_tasks.pause(selected);
            else if(rx>=96&&rx<174)g_tasks.resume(selected);
            else if(rx>=182&&rx<260)g_tasks.finish(selected,TASK_KILLED,-9);
            else if(rx>=270&&rx<318){if(offset)offset--;}
            else if(rx>=326&&rx<382){if(count==ROWS&&offset<TaskScheduler::CAP-ROWS)offset++;}
        }
        g_evt_dirty=true;
    }
};
static void task_manager_open(){
    if(g_task_window_open)return;
    if(wm.get_num_windows()>=16)return;
    wm.add_window(new TaskManagerWindow());g_evt_dirty=true;
}
