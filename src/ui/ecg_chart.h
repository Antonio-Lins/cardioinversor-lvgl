#ifndef ECG_CHART_H
#define ECG_CHART_H

#include "lvgl/lvgl.h"

#define ECG_POINTS     300
#define ECG_TIMER_MS   20    /* 20ms = 50Hz (ajuste como quiser) */

/* Cria um gráfico ECG dentro de `parent` e retorna o objeto chart */
lv_obj_t * ecg_chart_create(lv_obj_t * parent);

#endif
