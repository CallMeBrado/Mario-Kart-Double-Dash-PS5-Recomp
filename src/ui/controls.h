/* SPDX-License-Identifier: GPL-3.0-or-later
 * Controls tab. Coordinates refer to the controller art already embedded
 * for the player-count screen, sampled here at half resolution. */
static void controller_diagram(Canvas c,const Ui *ui,int x,int y,int selected)
{
    static const int pin[16][2]={
        {0,0},{143,143},{265,143},{293,49},
        {85,71},{105,91},{85,111},{65,91},{86,20},{322,20},
        {86,46},{322,46},{323,63},{351,91},{323,119},{295,91}
    };
    if (ui->controller_art) {
        for (int j=0;j<288;j++) for (int i=0;i<408;i++) {
            const unsigned char *a=ui->controller_art+3*((108+2*j)*1200+225+2*i);
            const unsigned char *b=a+3600;
            uint32_t pixel=0xff000000;
            for (int k=0;k<3;k++)
                pixel|=(unsigned)(a[k]+a[k+3]+b[k]+b[k+3]+2)/4<<(16-8*k);
            c.p[(y+j)*c.stride+x+i]=pixel;
        }
    }
    /* Labels on the four face buttons follow the on-screen style, even
     * while the actual controller remains a DualSense. */
    for (int k=12;k<=15;k++) {
        int cx=x+pin[k][0],cy=y+pin[k][1];
        button(c,cx,cy,k==14 ? 1 : k==13 ? 0 : k==15 ? 2 : 3,ui->tune.glyphs);
    }
    if (selected<1 || selected>15) return;
    int cx=x+pin[selected][0],cy=y+pin[selected][1];
    if (selected>=8 && selected<=11) {
        rounded(c,cx-27,cy-12,54,25,8,action);
        center(c,cx,cy+6,17,white,pad_label(ui->tune.glyphs,selected));
    } else {
        int r=selected>=12 ? 20 : selected<=2 ? 24 : 12;
        for (int j=-r;j<=r;j++) for (int i=-r;i<=r;i++) {
            int d=i*i+j*j;
            if (d<=r*r && d>=(r-4)*(r-4)) blend(c,cx+i,cy+j,highlight,255);
        }
    }
}

static void controls_panel(Canvas c,const Ui *ui,const UiStats *stats)
{
    static const char *const fields[]={"Player","Layout","Button mapping","Button style",
        "Vibration","Test rumble","Swap sticks","Right dead zone","Trigger threshold",
        "Restore player","Close"};
    _Static_assert(COUNT(fields)==COUNT(control_rows),"Missing control row");
    const int editing=ui->editing,style=ui->tune.glyphs;
    const PadConfig *p=&ui->tune.pad[ui->player];
    const int selected=control_rows[ui->row];
    const int index=editing ? ui->binding : ui->row;
    const int count=editing ? BIND_COUNT : COUNT(control_rows);
    const int pitch=editing ? 35 : 38;
    const int left=X+472,top=TOP+177;
    char buf[112];
    rounded(c,X,top,452,418,14,white);
    rounded(c,left,top,ROW_W-472,418,14,white);
    for (int i=0;i<count;i++) {
        int y=top+2+i*pitch;
        int row=editing ? ASSIGN : control_rows[i];
        const int focus=i==index;
        const int adjust=!editing && row!=ASSIGN && row!=TEST_PAD && row!=RESTORE && row!=CLOSE_MENU;
        if (focus) rounded(c,X+4,y,444,pitch-3,9,ui->listen ? band : action);
        int base=y+(pitch-3)/2+7;
        label(c,X+18,base,20,focus ? white : ink,editing ? actions[i] : fields[i]);
        const char *v=editing ? (focus && ui->listen ? "Press a button" : pad_label(style,p->keys[i]))
                      : row==CLOSE_MENU ? "Return" : value_text(ui,row,buf,sizeof buf);
        center(c,X+346,base,19,focus ? white : band,v);
        if (focus && adjust) {
            center(c,X+262,base,20,white,"<");
            center(c,X+430,base,20,white,">");
        }
    }
    const int connected=!!(stats->pad_mask&(1u<<ui->player));
    snprintf(buf,sizeof buf,"P%d    %s",ui->player+1,layouts[p->layout]);
    label(c,left+17,top+31,21,band,buf);
    const char *state=connected ? "Connected" : "Offline";
    label(c,left+397-ui_label_width(17,state),top+30,17,connected ? 0xff08765a : key,state);
    int k=editing ? p->keys[ui->binding] : selected==SWAP ? (p->swap_sticks ? 2 : 1) :
          selected==RIGHT_DEAD ? 2 : selected==TRIGGER ? 9 : p->keys[0];
    controller_diagram(c,ui,left+4,top+41,k);
    const char *title=editing ? actions[ui->binding] : selected==GLYPHS ? "Button style" :
        selected==TEST_PAD || selected==VIBRATION ? "Vibration" :
        selected==TRIGGER ? "Trigger threshold" : selected==RIGHT_DEAD ? "Right dead zone" :
        selected==SWAP ? "Steering stick" : selected==RESTORE ? "Restore Classic" : "Accelerate";
    const char *value=ui->listen ? "..." : selected==GLYPHS || selected==TRIGGER || selected==RIGHT_DEAD
         ? value_text(ui,selected,buf,sizeof buf) : selected==VIBRATION || selected==TEST_PAD
         ? value_text(ui,VIBRATION,buf,sizeof buf) : selected==RESTORE ? "Confirm" : pad_label(style,k);
    rounded(c,left+12,top+321,392,43,9,0xffeaf0ff);
    label(c,left+25,top+350,20,band,title);
    label(c,left+378-ui_label_width(22,value),top+350,22,action,value);
    const char *tip=ui->listen ? "Press a button. Touchpad cancels." :
        editing ? "Used buttons swap automatically." :
        selected==PLAYER ? "Settings follow the player slot." :
        selected==LAYOUT ? "Classic, Modern or saved Custom." :
        selected==ASSIGN ? "Choose an action, then a button." :
        selected==GLYPHS ? "Shared by all players on this screen." :
        selected==VIBRATION || selected==TEST_PAD ? !connected ? "Connect this controller to test." :
            !p->rumble ? "Raise vibration to test." : ui->test_until ? "Sending a short pulse..." : "Test sends a short pulse." :
        selected==RESTORE ? "Resets this slot and its custom map." :
        selected==TRIGGER ? "Lower values respond sooner." :
        selected==SWAP ? "Swaps left and right stick inputs." :
        selected==RIGHT_DEAD ? "Increase to reduce stick drift." : "Menu controls stay the same.";
    center(c,left+208,top+395,17,key,tip);
    button(c,X+16,TOP+638,1,style);
    label(c,X+41,TOP+645,19,ink,editing ? "Assign" : "Select");
    button(c,X+166,TOP+638,0,style);
    label(c,X+191,TOP+645,19,ink,editing ? "Back" : "Close");
    button(c,X+303,TOP+638,2,style);
    label(c,X+328,TOP+645,19,ink,editing ? "Reset button" : "Reset value");
    snprintf(buf,sizeof buf,editing ? "Up/Down   Action" : "D-pad   Adjust       %s/%s   Tabs",
             pad_label(style,10),pad_label(style,11));
    label(c,X+ROW_W-ui_label_width(19,buf),TOP+645,19,ink,buf);
}
