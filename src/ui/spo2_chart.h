#ifndef SPO2_CHART_H
#define SPO2_CHART_H

#include "lvgl/lvgl.h"

typedef struct {
    lv_obj_t * chart;
    lv_chart_series_t * ser;
    lv_timer_t * timer; /* opcional: simulação interna */
} spo2_ctx_t;

spo2_ctx_t * spo2_chart_create(lv_obj_t * parent);
void spo2_chart_set_value(spo2_ctx_t * ctx, int value);

#endif /* SPO2_CHART_H */
