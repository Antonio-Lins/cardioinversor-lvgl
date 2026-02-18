#include "spo2_chart.h"
#include <stdlib.h>

// Defines únicos
#define SPO2_POINTS 100
#define SPO2_TIMER_MS 800
#define SPO2_SERIES_COUNT 2 // duas séries para variação visual

typedef struct {
    lv_obj_t * chart;
    lv_chart_series_t * ser[SPO2_SERIES_COUNT];
    lv_timer_t * timer;
    int last_value[SPO2_SERIES_COUNT];
} spo2_internal_t;
static void spo2_timer_cb(lv_timer_t * t) {
    spo2_internal_t * s = (spo2_internal_t *)lv_timer_get_user_data(t);
    if(!s || !s->chart) return;

    // Série 1: variação suave
    int delta1 = (rand() % 3) - 1; // -1,0,1
    int v1 = s->last_value[0] + delta1;
    if(v1 < 90) v1 = 90;
    if(v1 > 100) v1 = 100;
    s->last_value[0] = v1;
    lv_chart_set_next_value(s->chart, s->ser[0], v1);

    // Série 2: variação com picos/ruído
    int delta2 = (rand() % 7) - 3; // -3 a +3
    int v2 = s->last_value[1] + delta2;
    if(rand() % 20 == 0) v2 = 95 + (rand() % 6); // pico ocasional
    if(v2 < 88) v2 = 88;
    if(v2 > 100) v2 = 100;
    s->last_value[1] = v2;
    lv_chart_set_next_value(s->chart, s->ser[1], v2);

    lv_chart_refresh(s->chart);
}

// Callback para liberar memória ao deletar o chart
static void chart_delete_event(lv_event_t * e) {
    spo2_internal_t * s = (spo2_internal_t *)lv_event_get_user_data(e);
    if(!s) return;
    if(s->timer) lv_timer_del(s->timer);
    lv_free(s);
}

spo2_ctx_t * spo2_chart_create(lv_obj_t * parent) {
    spo2_internal_t * s = lv_malloc(sizeof(spo2_internal_t));
    if(!s) return NULL;
    s->last_value[0] = 98; // série principal
    s->last_value[1] = 96; // série secundária

    lv_obj_t * chart = lv_chart_create(parent);
    lv_obj_set_size(chart, lv_pct(100), lv_pct(100));
    lv_obj_align(chart, LV_ALIGN_CENTER, 0, 0);
    lv_obj_clear_flag(chart, LV_OBJ_FLAG_SCROLLABLE);
    // Estilo geral
    lv_obj_set_style_bg_opa(chart, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(chart, 0, 0);
    lv_chart_set_div_line_count(chart, 0, 0);
    lv_obj_set_style_line_color(chart, lv_color_hex(0x000000), LV_PART_MAIN);

    lv_chart_set_type(chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(chart, SPO2_POINTS);
    lv_chart_set_update_mode(chart, LV_CHART_UPDATE_MODE_SHIFT);
    lv_chart_set_range(chart, LV_CHART_AXIS_PRIMARY_Y, 0, 100);
    lv_chart_set_div_line_count(chart, 0, 0);

    // Série 1: linha sólida azul
    s->ser[0] = lv_chart_add_series(chart, lv_color_hex(0x00E0FF), LV_CHART_AXIS_PRIMARY_Y);
    lv_obj_set_style_line_width(chart, 2, LV_PART_ITEMS);
    lv_obj_set_style_line_rounded(chart, true, LV_PART_ITEMS);
    lv_obj_set_style_line_color(chart, lv_color_hex(0x00E0FF), LV_PART_ITEMS);

    // Série 2: linha vermelha mais fina (sem dash, pois não existe na sua LVGL)
    s->ser[1] = lv_chart_add_series(chart, lv_color_hex(0xFF5050), LV_CHART_AXIS_PRIMARY_Y);
    lv_obj_set_style_line_width(chart, 1, LV_PART_INDICATOR);
    lv_obj_set_style_line_color(chart, lv_color_hex(0xFF5050), LV_PART_INDICATOR);

    // Preenchimento sob a série 1 (efeito visual)
    lv_obj_set_style_bg_color(chart, lv_color_hex(0xE0F7FA), LV_PART_ITEMS);
    lv_obj_set_style_bg_opa(chart, LV_OPA_20, LV_PART_ITEMS);

    // Inicializar valores
    for(int i = 0; i < SPO2_POINTS; i++) {
        lv_chart_set_next_value(chart, s->ser[0], s->last_value[0]);
        lv_chart_set_next_value(chart, s->ser[1], s->last_value[1]);
    }
    lv_chart_refresh(chart);

    s->chart = chart;
    s->timer = lv_timer_create(spo2_timer_cb, SPO2_TIMER_MS, s);
    lv_obj_add_event_cb(chart, chart_delete_event, LV_EVENT_DELETE, s);

    return (spo2_ctx_t *)s;
}
// Permite setar valor manualmente para a série principal
void spo2_chart_set_value(spo2_ctx_t * ctx, int value) {
    if(!ctx) return;
    spo2_internal_t * s = (spo2_internal_t *)ctx;
    if(value < 0) value = 0;
    if(value > 100) value = 100;
    s->last_value[0] = value;
    lv_chart_set_next_value(s->chart, s->ser[0], value);
    lv_chart_refresh(s->chart);
}
