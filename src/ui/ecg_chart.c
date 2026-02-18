#include "ecg_chart.h"

/* ================= CONFIG ================= */

#define ECG_AMPLITUDE  1
#define ECG_BASELINE   0

/* ================= CONTEXT ================= */

typedef struct {
    lv_obj_t * chart;
    lv_chart_series_t * ser;
    lv_timer_t * timer;
} ecg_ctx_t;

static void chart_delete_event(lv_event_t * e)
{
    ecg_ctx_t * ctx = (ecg_ctx_t *)lv_event_get_user_data(e);
    if(ctx) {
        if(ctx->timer) lv_timer_del(ctx->timer);
        lv_free(ctx);
    }
}

/* Onda P-QRS-T (1 batimento) */
static const int16_t ecg_waveform[] = {
     10,  2,  4,  6,  4,  2,  0,      /* P */
     0, -4, -8, 60, 90, -30,  0,     /* QRS */
     0,  2,  4,  6,  4,  2,  0        /* T */
};

#define ECG_WAVE_SIZE (sizeof(ecg_waveform) / sizeof(ecg_waveform[0]))

/* ================= TIMER ================= */

static void ecg_timer_cb(lv_timer_t * timer)
{
    ecg_ctx_t * ctx = (ecg_ctx_t *)lv_timer_get_user_data(timer);
    if(!ctx || !ctx->chart || !ctx->ser) return;

    static uint32_t wave_pos = 0;

    int32_t v = ECG_BASELINE + (ecg_waveform[wave_pos] * ECG_AMPLITUDE);
    wave_pos = (wave_pos + 1) % ECG_WAVE_SIZE;

    /* Empurra o traço para a esquerda e adiciona o próximo ponto */
    lv_chart_set_next_value(ctx->chart, ctx->ser, v);
    lv_chart_refresh(ctx->chart);
}

/* ================= CREATE ================= */

lv_obj_t * ecg_chart_create(lv_obj_t * parent)
{
    lv_obj_t * chart = lv_chart_create(parent);

    /* O chart ocupa todo o container */
    lv_obj_set_size(chart, lv_pct(100), lv_pct(100));
    lv_obj_align(chart, LV_ALIGN_CENTER, 0, 0);

    /* Evita qualquer scroll */
    lv_obj_clear_flag(chart, LV_OBJ_FLAG_SCROLLABLE);

    /* Tipo + comportamento "andando" */
    lv_chart_set_type(chart, LV_CHART_TYPE_LINE);
    lv_chart_set_point_count(chart, ECG_POINTS);
    lv_chart_set_update_mode(chart, LV_CHART_UPDATE_MODE_SHIFT);
    lv_chart_set_range(chart, LV_CHART_AXIS_PRIMARY_Y, -100, 100);

    /* Visual estilo monitor */
    lv_obj_set_style_bg_opa(chart, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(chart, 0, 0);

    /* Tira divisões/linhas internas para visual mais clean */
    lv_chart_set_div_line_count(chart, 0, 0);

    lv_chart_series_t * ser = lv_chart_add_series(chart, lv_color_hex(0x00FF00), LV_CHART_AXIS_PRIMARY_Y);

    /* Estilo da linha */
    /* Tornar a linha mais fina e com cantos arredondados para suavidade */
    lv_obj_set_style_line_width(chart, 1, LV_PART_ITEMS);
    lv_obj_set_style_line_rounded(chart, true, LV_PART_ITEMS);
    lv_obj_set_style_line_color(chart, lv_color_hex(0x00FF00), LV_PART_ITEMS);

    /* Inicializa com baseline pra não começar “vazio” */
    for(int i = 0; i < ECG_POINTS; i++) {
        lv_chart_set_next_value(chart, ser, ECG_BASELINE);
    }
    lv_chart_refresh(chart);

    /* Timer do ECG (contexto por instância) */
    ecg_ctx_t * ctx = (ecg_ctx_t *)lv_malloc(sizeof(ecg_ctx_t));
    if(ctx) {
        ctx->chart = chart;
        ctx->ser = ser;
        ctx->timer = lv_timer_create(ecg_timer_cb, ECG_TIMER_MS, NULL);
        lv_timer_set_user_data(ctx->timer, ctx);
        lv_obj_add_event_cb(chart, chart_delete_event, LV_EVENT_DELETE, ctx);
    }

    return chart;
}
