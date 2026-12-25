#ifndef DESKTOP_WIFI_SETTINGS_WINDOW_H
#define DESKTOP_WIFI_SETTINGS_WINDOW_H
#include "../base_window.h"

// The window is backed by actual kernel interface/IPv4 state. Association
// is never inferred from the presence of PC hardware or the virtual NIC.
class WifiSettingsWindow : public BaseAppWindow {
    bool queue_error_=false;
    void text(int cx,int cy,int dy,const char* t,uint32_t color=0x202830) {
        draw_string(t,cx+12,cy+dy,color);
    }
    void value(int cx,int cy,int dy,const char* label,uint32_t ip) {
        char b[64];char* o=net_cat(b,label);net_ipstr(o,ip);
        text(cx,cy,dy,b);
    }
    void button(int cx,int cy,int bx,int by,int w,const char* label,bool disabled=false){
        draw_button(cx+bx,cy+by,w,24,false,disabled?0xC9CDD0:0xE3E7EA);
        draw_string_centered(label,cx+bx,cy+by,w,24,disabled?0x777777:0x17232B);
    }
public:
    WifiSettingsWindow(int x,int y):BaseAppWindow(x,y,440,320,"Wi-Fi / Network Settings"){}
    uint32_t bg_color() const override {return 0xF6F8FA;}
    void draw_content(int cx,int cy,int cw,int ch) override {
        (void)cw;(void)ch;
        NetReadyStage stage=net_stage();
        const char* status=stage==NET_READY_NO_INTERFACE?"No supported interface":
            stage==NET_READY_NO_LINK?"Link down":stage==NET_READY_NO_IP?"Waiting for IP":
            stage==NET_READY_NO_DNS?"IP acquired; DNS missing":"IP configured (test HTTPS)";
        draw_rect_filled(cx+10,cy+9,420,29,stage==NET_READY_CONFIGURED?0xDBF2E4:0xF6E6CA);
        text(cx,cy,19,status,stage==NET_READY_CONFIGURED?0x14532D:0x795300);
        char b[80];char* o=net_cat(b,"Interface: ");net_cat(o,g_nic_name);text(cx,cy,48,b);
        if(g_nic_type==NIC_E1000||g_nic_type==NIC_RTL8139){
            text(cx,cy,63,"Ethernet (QEMU may use host Wi-Fi).");
            text(cx,cy,78,"Connect SSID/password in host Wi-Fi settings.");
        }else if(g_nic_type==NIC_RTL8821CE&&g_wifi_backend_ready){
            text(cx,cy,63,wifi_native_link()?"Native Wi-Fi authorized":"Native Wi-Fi not associated");
            text(cx,cy,78,"Native radio via board-specific backend.");
        }else if(g_wifi.present){
            text(cx,cy,63,"RTL8821CE detected; RF driver not ready.");
            text(cx,cy,78,"Use host Wi-Fi + QEMU or supported Ethernet.");
        }else{
            text(cx,cy,63,"No registered Wi-Fi radio backend.");
            text(cx,cy,78,"For QEMU, use the host Wi-Fi launcher.");
        }
        value(cx,cy,102,"IPv4:    ",g_ip);
        value(cx,cy,117,"Mask:    ",g_mask);
        value(cx,cy,132,"Gateway: ",g_gw);
        value(cx,cy,147,"DNS:     ",g_dns);
        text(cx,cy,164,g_net_configured?"Address source: DHCP":(g_ip?"Address source: manual":"Address source: not configured"));
        draw_rect_filled(cx+10,cy+181,420,1,0xCCD4DC);
        if(queue_error_)text(cx,cy,189,"Could not queue; service busy/unavailable.",0xA12424);
        else if(g_net_settings_pending)text(cx,cy,189,g_net_settings_op==NET_SETTINGS_RENEW?"Renewing DHCP...":"Testing Google HTTPS...");
        else if(!g_net_settings_op)text(cx,cy,189,"HTTPS status: not tested");
        else if(g_net_settings_generation!=g_net_config_generation)text(cx,cy,189,"Network changed; retest HTTPS.");
        else if(g_net_settings_rc)text(cx,cy,189,net_settings_error(g_net_settings_rc),0xA12424);
        else if(g_net_settings_op==NET_SETTINGS_RENEW)text(cx,cy,189,"DHCP acquired; now test HTTPS.",0x14532D);
        else{
            o=net_cat(b,"Google: verified TLS, HTTP ");net_u32(o,g_net_settings_http_code);
            text(cx,cy,189,b,0x14532D);
        }
        text(cx,cy,207,"HTTPS test contacts www.google.com:443.");
        bool locked=g_net_settings_pending||g_net_quarantined;
        button(cx,cy,10,228,128,"Renew DHCP",locked);
        button(cx,cy,150,228,128,"Test HTTPS",locked);
        button(cx,cy,290,228,140,"Open Browser");
        text(cx,cy,267,"TLS check is not a full page-render test.",0x596675);
    }
    void on_click(int rx,int ry) override {
        if(ry<228||ry>=252)return;
        if(rx>=290&&rx<430){launch_terminal_with_command("web");return;}
        if(g_net_settings_pending||g_net_quarantined)return;
        int op=rx>=10&&rx<138?NET_SETTINGS_RENEW:(rx>=150&&rx<278?NET_SETTINGS_TEST:NET_SETTINGS_NONE);
        if(op!=NET_SETTINGS_NONE){queue_error_=!rtos_queue_network_settings(op);g_evt_dirty=true;}
    }
};
#endif
