#include "screen_main.h"
#include "lvgl/lvgl.h"
#include "screen_monitor_a.h"

#define RIGHT_PANEL_W   260
#define BOTTOM_PANEL_H  180

void screen_main_create(void)
{
    /* Carrega a tela Monitor A por padrão */
    lv_obj_t * scr_a = screen_monitor_a_create();
    lv_scr_load(scr_a);
}
