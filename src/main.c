/**
 * @file main.c
 */

/*********************
 *      INCLUDES
 *********************/
#ifndef _DEFAULT_SOURCE
#define _DEFAULT_SOURCE
#endif

#include <stdlib.h>
#include <stdio.h>
#include <time.h>

#ifdef _MSC_VER
#include <Windows.h>
#else
#include <unistd.h>
#endif

#include "lvgl/lvgl.h"
#include "hal/hal.h"

/* UI */
#include "ui/screen_main.h"

/*********************
 *      DEFINES
 *********************/
#define DISP_WIDTH   1080
#define DISP_HEIGHT   600

/*********************
 *      MAIN
 *********************/
int main(int argc, char ** argv)
{
    (void)argc;
    (void)argv;

    /* Inicializa LVGL */
    lv_init();

    /* Inicializa HAL + SDL com resolução do display */
    sdl_hal_init(DISP_WIDTH, DISP_HEIGHT);

    srand(time(NULL));

    /* Cria tela principal */
    screen_main_create();

    /* Loop principal */
    while(1) {
        uint32_t sleep_time = lv_timer_handler();
        if(sleep_time == LV_NO_TIMER_READY) {
            sleep_time = LV_DEF_REFR_PERIOD;
        }

    #ifdef _MSC_VER
        Sleep(sleep_time);
    #else
        usleep(sleep_time * 1000);
    #endif
    }

    return 0;
}
