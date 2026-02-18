#include "screen_monitor_a.h"
#include "screen_monitor_b.h"
#include "lvgl/lvgl.h"
#include "ecg_chart.h"
#include "spo2_chart.h"
#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#include <math.h>

#define CURVE_POINTS 150
#define CURVE_TIMER_MS 100

/* Estrutura para monitorar valores e alarmes */
typedef struct {
	lv_obj_t * card;
	lv_obj_t * value_label;
	int current_value;
	int min_value;
	int max_value;
	lv_color_t normal_color;
	lv_color_t alarm_color;
	bool alarm_active;
	bool blink_state;
} monitor_card_t;

/* Filtro passa-baixa simples por canal */
typedef struct {
	float y;      /* estado do filtro */
	bool init;
} lp_filter_t;

static inline int32_t lowpass_i32(lp_filter_t *f, int32_t x, float alpha)
{
	if(!f->init) { f->y = (float)x; f->init = true; }
	f->y = f->y + alpha * ((float)x - f->y);
	return (int32_t)(f->y + 0.5f);
}

/* Gerador simples de ECG (soma de gaussianas por batimento) */
typedef struct {
	float phase;        /* 0..1 dentro do batimento */
	float bpm;          /* batimentos por minuto */
	float fs;           /* taxa de amostragem (pontos por segundo) */
	float baseline;     /* valor base no seu range (ex: 50) */
	float gain;         /* amplitude (ex: 35) */
	float noise;        /* ruído leve */
} ecg_gen_t;

static inline float gauss(float x, float mu, float sigma)
{
	float d = (x - mu) / sigma;
	return (float)expf(-0.5f * d * d);
}

static int32_t ecg_next(ecg_gen_t *g)
{
	/* avança fase */
	float dphase = (g->bpm / 60.0f) / g->fs; /* batimentos/seg / amostras/seg */
	g->phase += dphase;
	if(g->phase >= 1.0f) g->phase -= 1.0f;

	float t = g->phase; /* 0..1 */

	/* Componentes do ECG (ajuste os parâmetros pra ficar igual ao modelo) */
	float p   = 0.12f * gauss(t, 0.18f, 0.035f);   /* P (pequena) */
	float q   = -0.18f * gauss(t, 0.38f, 0.010f);  /* Q (pequena negativa) */
	float r   = 1.00f * gauss(t, 0.40f, 0.008f);   /* R (ALTA e estreita) */
	float s   = -0.25f * gauss(t, 0.42f, 0.012f);  /* S (negativa) */
	float tw  = 0.30f * gauss(t, 0.70f, 0.060f);   /* T (média e larga) */

	float y = p + q + r + s + tw;

	/* ruído bem leve (opcional) */
	float n = 0.0f;
	if(g->noise > 0.0f) {
		n = ((float)(rand() % 2001) - 1000.0f) / 1000.0f; /* -1..1 */
		n *= g->noise;
	}

	float out = g->baseline + g->gain * (y + n);

	/* clampa pro range do chart */
	if(out < 0) out = 0;
	if(out > 100) out = 100;

	return (int32_t)(out + 0.5f);
}

/* Gerador por template: 3 picos (tri-peaks) + pausa */
typedef struct {
	uint16_t idx;          /* posição atual no template+pausa */
	uint16_t beat_len;     /* tamanho do template */
	uint16_t pause_len;    /* quantos pontos fica "reto" */
	int32_t  base;         /* baseline no chart (ex: 50) */
	int32_t  small;        /* amplitude do pico pequeno (opcional) */
	int32_t  big;          /* amplitude do pico grande */
	int32_t  mid;          /* amplitude do pico médio (opcional) */
} tri_peak_ecg_t;

/* Formato base do batimento (valores -1000..1000 aprox) – 3 picos */
static const int16_t tri_shape[] = {
	0, 0, 0, 0,
	0, 120, 260, 120, 0,
	0, -40, 0,
	0, 300, 700, 1000, 650, 250, 0,
	0, 180, 420, 180, 0,
	0, 0, 0
};

static inline int32_t tri_peak_next(tri_peak_ecg_t *g)
{
	uint16_t total = g->beat_len + g->pause_len;

	int32_t y = 0;

	if(g->idx < g->beat_len) {
		int16_t v = tri_shape[g->idx]; /* -1000..1000 approx */
		y = g->base + (v * g->big) / 1000; /* escala pelo campo big */
	} else {
		y = g->base; /* pausa */
	}

	g->idx++;
	if(g->idx >= total) g->idx = 0;

	return y;
}

/* Estrutura para dados dinâmicos do gráfico */
typedef struct {
	lv_obj_t * chart;
	lv_chart_series_t * ser;
	int base_value;
	int peak_offset;
	int peak_frequency;
	int counter;
	const char * channel_name;
	lp_filter_t filt; /* filtro low-pass por canal */
	ecg_gen_t ecg; /* gerador ECG por canal (se aplicável) */
	tri_peak_ecg_t tri; /* gerador template tri-peak por canal (opcional) */
} chart_data_t;

static monitor_card_t ecg_monitor = {0};
static monitor_card_t spo2_monitor = {0};
static monitor_card_t pi_monitor = {0};
static monitor_card_t co2_monitor = {0};

/* Dados dos gráficos para atualização dinâmica */
static chart_data_t chart_data[6] = {0};
static int chart_count = 0;

/* Timer para animar alarmes (blink) */
static lv_timer_t * alarm_blink_timer = NULL;
static lv_timer_t * heartbeat_timer = NULL;
static lv_timer_t * curve_update_timer = NULL;

/* Referências para elementos animados */
static lv_obj_t * ecg_heart_icon = NULL;
static lv_obj_t * spo2_tick_icon = NULL;
static bool heart_blink_state = false;
static int spo2_tick_counter = 0;

/* Callback para atualizar gráficos com picos variáveis */
static void curve_update_timer_cb(lv_timer_t * timer)
{
	LV_UNUSED(timer);
	
	static int debug_counter = 0;

	if(chart_count < 1) {
		if(debug_counter++ % 100 == 0) {
			printf("[DEBUG] Timer executado, mas chart_count = %d\n", chart_count);
		}
		return;
	}

	/* Atualiza cada chart registrado. Por enquanto apenas os charts com label
	   "dII" ou "ECG" usam o gerador ECG; outros permanecem inalterados. */
	for(int i = 0; i < chart_count; i++) {
		chart_data_t * data = &chart_data[i];
		if(!data->chart || !data->ser) continue;

		/* Se for canal ECG/dII, gerar próximo ponto com o gerador */
		if(data->channel_name && (strcmp(data->channel_name, "ECG") == 0 || strcmp(data->channel_name, "dII") == 0)) {
			int32_t v = tri_peak_next(&data->tri);
			if(v < 0) v = 0;
			if(v > 100) v = 100;
			lv_chart_set_next_value(data->chart, data->ser, v);
			lv_obj_invalidate(data->chart);

			if(data->counter % 10 == 0) {
				printf("[DEBUG] ECG tri update #%d: value=%d counter=%d\n", debug_counter, v, data->counter);
			}
			data->counter++;
			debug_counter++;
			continue;
		}

		/* Outros canais: (não atualizados por enquanto) */
	}
}

/* Callback para atualizar cores e estados de alarme */
static void update_alarm_state(monitor_card_t * mon, int new_value)
{
	if(!mon || !mon->card || !mon->value_label) return;

	mon->current_value = new_value;
	bool should_alarm = (new_value < mon->min_value || new_value > mon->max_value);

	if(should_alarm != mon->alarm_active) {
		mon->alarm_active = should_alarm;
		mon->blink_state = false;
	}
}

/* Callback para animar ícone do coração e tick do SpO2 */
static void heartbeat_anim_cb(lv_timer_t * timer)
{
	LV_UNUSED(timer);

	/* Piscar coração do ECG (120 bpm ~ 500ms por batida) */
	if(ecg_heart_icon) {
		heart_blink_state = !heart_blink_state;
		if(heart_blink_state) {
			lv_obj_set_style_text_opa(ecg_heart_icon, LV_OPA_COVER, 0);
		} else {
			lv_obj_set_style_text_opa(ecg_heart_icon, LV_OPA_30, 0);
		}
	}

	/* Tick animado no SpO2 (pulsar) */
	if(spo2_tick_icon) {
		spo2_tick_counter++;
		if(spo2_tick_counter > 4) spo2_tick_counter = 0;
		/* Pulsar entre 100% e 50% de opacidade */
		uint8_t opa = (spo2_tick_counter < 2) ? LV_OPA_COVER : LV_OPA_50;
		lv_obj_set_style_text_opa(spo2_tick_icon, opa, 0);
	}
}

/* Callback do timer para piscar texto de alarme */
static void alarm_blink_cb(lv_timer_t * timer)
{
	LV_UNUSED(timer);

	/* Piscar ECG */
	if(ecg_monitor.alarm_active && ecg_monitor.value_label) {
		ecg_monitor.blink_state = !ecg_monitor.blink_state;
		lv_color_t color = ecg_monitor.blink_state ? ecg_monitor.alarm_color : lv_color_hex(0x333333);
		lv_obj_set_style_text_color(ecg_monitor.value_label, color, 0);
	}

	/* Piscar SpO2 */
	if(spo2_monitor.alarm_active && spo2_monitor.value_label) {
		spo2_monitor.blink_state = !spo2_monitor.blink_state;
		lv_color_t color = spo2_monitor.blink_state ? spo2_monitor.alarm_color : lv_color_hex(0x333333);
		lv_obj_set_style_text_color(spo2_monitor.value_label, color, 0);
	}

	/* Piscar PI */
	if(pi_monitor.alarm_active && pi_monitor.value_label) {
		pi_monitor.blink_state = !pi_monitor.blink_state;
		lv_color_t color = pi_monitor.blink_state ? pi_monitor.alarm_color : lv_color_hex(0x333333);
		lv_obj_set_style_text_color(pi_monitor.value_label, color, 0);
	}

	/* Piscar CO2 */
	if(co2_monitor.alarm_active && co2_monitor.value_label) {
		co2_monitor.blink_state = !co2_monitor.blink_state;
		lv_color_t color = co2_monitor.blink_state ? co2_monitor.alarm_color : lv_color_hex(0x333333);
		lv_obj_set_style_text_color(co2_monitor.value_label, color, 0);
	}
}

/* Helper para criar chart empilhado (curva) com escala lateral */
static lv_obj_t * create_stacked_chart(lv_obj_t * parent, 
                                        const char * label, 
                                        lv_color_t color,
                                        int32_t height,
                                        const char * value,
                                        const char * unit,
                                        int peak_offset,
                                        int peak_frequency)
{
    /* Container externo (ROW: escala + chart) */
    lv_obj_t * container = lv_obj_create(parent);
    lv_obj_set_size(container, lv_pct(100), height);
    lv_obj_clear_flag(container, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_color(container, lv_color_hex(0x0A0A0A), 0);
    lv_obj_set_style_bg_opa(container, LV_OPA_COVER, 0);
    lv_obj_set_style_border_width(container, 0, 0);
    lv_obj_set_style_radius(container, 8, 0);
    lv_obj_set_style_pad_all(container, 4, 0);
    lv_obj_set_style_pad_gap(container, 2, 0);
    lv_obj_set_flex_flow(container, LV_FLEX_FLOW_ROW);

	/* (color_bar será criado depois, entre escala e chart) */

    /* Escala lateral esquerda - Compacta */
    lv_obj_t * scale_panel = lv_obj_create(container);
    lv_obj_clear_flag(scale_panel, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(scale_panel, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(scale_panel, 0, 0);
    lv_obj_set_style_pad_all(scale_panel, 0, 0);
    lv_obj_set_style_pad_gap(scale_panel, 0, 0);
    lv_obj_set_flex_flow(scale_panel, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_size(scale_panel, LV_SIZE_CONTENT, lv_pct(100));

    /* Container para linha colorida + label da curva (ROW) */
    lv_obj_t * label_row = lv_obj_create(scale_panel);
    lv_obj_clear_flag(label_row, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(label_row, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(label_row, 0, 0);
    lv_obj_set_style_pad_all(label_row, 0, 0);
    lv_obj_set_style_pad_gap(label_row, 4, 0);
    lv_obj_set_flex_flow(label_row, LV_FLEX_FLOW_ROW);
    lv_obj_set_size(label_row, LV_SIZE_CONTENT, LV_SIZE_CONTENT);

    /* Label da curva (nome) */
    lv_obj_t * lbl_name = lv_label_create(label_row);
    lv_label_set_text(lbl_name, label);
    lv_obj_set_style_text_color(lbl_name, color, 0);
    lv_obj_set_style_text_font(lbl_name, &lv_font_montserrat_12, 0);

    /* Container para valor + unidade */
    lv_obj_t * value_cont = lv_obj_create(scale_panel);
    lv_obj_clear_flag(value_cont, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_set_style_bg_opa(value_cont, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(value_cont, 0, 0);
    lv_obj_set_style_pad_all(value_cont, 0, 0);
    lv_obj_set_style_pad_gap(value_cont, 0, 0);
    lv_obj_set_flex_flow(value_cont, LV_FLEX_FLOW_COLUMN);

    /* Valor */
    lv_obj_t * lbl_value = lv_label_create(value_cont);
    lv_label_set_text(lbl_value, value);
    lv_obj_set_style_text_color(lbl_value, color, 0);
    lv_obj_set_style_text_font(lbl_value, &lv_font_montserrat_12, 0);

    /* Unidade */
    lv_obj_t * lbl_unit = lv_label_create(value_cont);
    lv_label_set_text(lbl_unit, unit);
    lv_obj_set_style_text_color(lbl_unit, color, 0);
    lv_obj_set_style_text_font(lbl_unit, &lv_font_montserrat_12, 0);

	/* Criar a linha colorida ENTRE a escala (labels) e o chart, fazendo-a tocar o gráfico */
	lv_obj_t * color_bar = lv_obj_create(container);
	/* largura 6px, altura baseada no container/height para tocar o chart */
	lv_obj_set_size(color_bar, 6, height - 8);
	lv_obj_clear_flag(color_bar, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_color(color_bar, color, 0);
	lv_obj_set_style_bg_opa(color_bar, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(color_bar, 0, 0);
	lv_obj_set_style_border_width(color_bar, 0, 0);
	lv_obj_set_style_pad_all(color_bar, 0, 0);
	lv_obj_set_style_margin_all(color_bar, 0, 0);

	/* Chart */
	lv_obj_t * chart = lv_chart_create(container);
    lv_obj_set_size(chart, lv_pct(100), lv_pct(100));
    lv_obj_set_flex_grow(chart, 1);
    lv_obj_clear_flag(chart, LV_OBJ_FLAG_SCROLLABLE);
    
    /* Estilos do chart */
    lv_obj_set_style_bg_opa(chart, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(chart, 0, 0);
    
    /* Grid discreto (horizontal apenas) */
    lv_chart_set_div_line_count(chart, 3, 0);
    lv_obj_set_style_line_color(chart, lv_color_hex(0x222222), LV_PART_MAIN);
    lv_obj_set_style_line_width(chart, 1, LV_PART_MAIN);
    
	/* Chart - visual clean */
	lv_obj_set_style_bg_opa(chart, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(chart, 0, 0);
	lv_obj_set_style_pad_all(chart, 0, 0);

	/* Grid bem discreto (ou desliga total) */
	lv_chart_set_div_line_count(chart, 2, 0);                 /* só 2 linhas horizontais */
	lv_obj_set_style_line_color(chart, lv_color_hex(0x1B1B1B), LV_PART_MAIN);
	lv_obj_set_style_line_width(chart, 1, LV_PART_MAIN);

	/* Linha */
	lv_chart_set_type(chart, LV_CHART_TYPE_LINE);

	/* MUITO importante pra suavizar: mais pontos = linha mais “fluida” */
	lv_chart_set_point_count(chart, 240);                     /* teste 200~400 */

	lv_chart_set_update_mode(chart, LV_CHART_UPDATE_MODE_SHIFT);
	lv_chart_set_range(chart, LV_CHART_AXIS_PRIMARY_Y, 0, 100);

	/* Remove “bolinhas”/pontos */
	lv_obj_set_style_size(chart, 0, 0, LV_PART_INDICATOR);       /* some com markers */
	lv_obj_set_style_pad_hor(chart, 0, LV_PART_INDICATOR);
	lv_obj_set_style_pad_ver(chart, 0, LV_PART_INDICATOR);
    
    /* Serie com cor */
    lv_chart_series_t * ser = lv_chart_add_series(chart, color, LV_CHART_AXIS_PRIMARY_Y);
    
    /* Determinar espessura da linha: ECG mais grossa (3px), outras finas (1px) */
    int line_width = 1;
    if(strcmp(label, "ECG") == 0) {
        line_width = 3;  /* ECG com 3px */
    } else if(strcmp(label, "PI 2") == 0) {
        /* PI 2 será tracejada */
        lv_obj_set_style_line_dash_width(chart, 4, LV_PART_ITEMS);
        lv_obj_set_style_line_dash_gap(chart, 3, LV_PART_ITEMS);
    }
    
    /* Aplicar estilo de linha */
    lv_obj_set_style_line_width(chart, line_width, LV_PART_ITEMS);
    lv_obj_set_style_line_rounded(chart, true, LV_PART_ITEMS);
    lv_obj_set_style_line_color(chart, color, LV_PART_ITEMS);

    /* Preencher com dados iniciais variados */
    int init_val = 50;
    for(int i = 0; i < CURVE_POINTS; i++) {
        /* Variar os valores iniciais para parecer vivo */
        int var_val = init_val + (i % 10) - 5;
        if(var_val < 30) var_val = 30;
        if(var_val > 100) var_val = 100;
        lv_chart_set_next_value(chart, ser, var_val);
    }
    
	/* Posicionar a linha colorida para parecer que sai do gráfico: alinhar à esquerda do chart */
	lv_obj_align_to(color_bar, chart, LV_ALIGN_OUT_LEFT_MID, 0, 0);
	/* Ajustar altura para tocar o gráfico (um padding interno) */
	lv_obj_set_height(color_bar, lv_obj_get_height(chart) - 8);
	/* Trazer para frente */
	lv_obj_move_foreground(color_bar);

	/* Registrar dados do gráfico para atualização dinâmica */
	if(chart_count < 6) {
        chart_data[chart_count].chart = chart;
        chart_data[chart_count].ser = ser;
        chart_data[chart_count].base_value = 50;
        chart_data[chart_count].peak_offset = peak_offset;
        chart_data[chart_count].peak_frequency = peak_frequency;
        chart_data[chart_count].counter = 0;
		 chart_data[chart_count].channel_name = label;

		 /* Inicializar gerador ECG se o label indicar */
		 if(strcmp(label, "ECG") == 0 || strcmp(label, "dII") == 0) {
		     chart_data[chart_count].ecg.phase = 0.0f;
		     chart_data[chart_count].ecg.bpm = 120.0f;   /* ajuste inicial */
		     chart_data[chart_count].ecg.fs = 1000.0f / (float)CURVE_TIMER_MS; /* taxa baseada no timer */
		     chart_data[chart_count].ecg.baseline = 50.0f;
		     chart_data[chart_count].ecg.gain = 40.0f;
		    chart_data[chart_count].ecg.noise = 0.01f;

		    /* Inicializar tri-peak template também */
		    chart_data[chart_count].tri.idx = 0;
		    chart_data[chart_count].tri.beat_len = (uint16_t)(sizeof(tri_shape)/sizeof(tri_shape[0]));
		    chart_data[chart_count].tri.pause_len = 10; /* ajuste: 25..70 dependendo do timer */
		    chart_data[chart_count].tri.base = 50;
		    chart_data[chart_count].tri.small = 8;
		    chart_data[chart_count].tri.big = 45;
		    chart_data[chart_count].tri.mid = 25;
		 }

		 /* DEBUG: Print para verificar registro */
		 printf("[DEBUG] Gráfico %d registrado: %s, base_value=%d, peak_offset=%d, peak_frequency=%d\n",
			 chart_count, label, 50, peak_offset, peak_frequency);

		 chart_count++;
    }
    
    lv_chart_refresh(chart);

    return chart;
}

/* Helper para criar um card com titulo, valor e unidade */
static void create_info_card(lv_obj_t * parent,
							 const char * title_txt,
							 const char * value_txt,
							 const char * unit_txt,
							 lv_color_t color)
{
	lv_obj_t * card = lv_obj_create(parent);
	lv_obj_set_size(card, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
	lv_obj_set_flex_grow(card, 1);
	lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_color(card, lv_color_hex(0x151515), 0);
	lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(card, 12, 0);
	lv_obj_set_style_border_width(card, 0, 0);
	lv_obj_set_style_pad_all(card, 10, 0);
	lv_obj_set_style_pad_gap(card, 6, 0);
	lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);

	lv_obj_t * t = lv_label_create(card);
	lv_label_set_text(t, title_txt);
	lv_obj_set_style_text_color(t, lv_color_white(), 0);
	lv_obj_set_style_text_font(t, &lv_font_montserrat_16, 0);

	lv_obj_t * v = lv_label_create(card);
	lv_label_set_text(v, value_txt);
	lv_obj_set_style_text_color(v, color, 0);
	lv_obj_set_style_text_font(v, &lv_font_montserrat_24, 0);

	lv_obj_t * u = lv_label_create(card);
	lv_label_set_text(u, unit_txt);
	lv_obj_set_style_text_color(u, lv_color_white(), 0);
	lv_obj_set_style_text_font(u, &lv_font_montserrat_16, 0);
}

/* Helper para criar mini cards (footer) - compacto */
static lv_obj_t * create_mini_card(lv_obj_t * parent,
								   const char * title_txt,
								   const char * value_txt,
								   const char * unit_txt,
								   lv_color_t color,
								   int32_t w,
								   int32_t h,
								   const char * status_icon)
{
	lv_obj_t * card = lv_obj_create(parent);
	lv_obj_set_size(card, w, h);
	lv_obj_clear_flag(card, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_color(card, lv_color_hex(0x0F0F0F), 0);
	lv_obj_set_style_bg_opa(card, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(card, 8, 0);
	lv_obj_set_style_border_width(card, 0, 0);
	lv_obj_set_style_pad_all(card, 4, 0);
	lv_obj_set_style_pad_gap(card, 1, 0);
	lv_obj_set_flex_flow(card, LV_FLEX_FLOW_COLUMN);

	/* Container: título + ícone status */
	lv_obj_t * title_cont = lv_obj_create(card);
	lv_obj_clear_flag(title_cont, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_opa(title_cont, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(title_cont, 0, 0);
	lv_obj_set_style_pad_all(title_cont, 0, 0);
	lv_obj_set_style_pad_gap(title_cont, 2, 0);
	lv_obj_set_flex_flow(title_cont, LV_FLEX_FLOW_ROW);

	lv_obj_t * t = lv_label_create(title_cont);
	lv_label_set_text(t, title_txt);
	lv_obj_set_style_text_color(t, lv_color_white(), 0);
	lv_obj_set_style_text_font(t, &lv_font_montserrat_12, 0);

	/* Ícone de status */
	if(status_icon && status_icon[0]) {
		lv_obj_t * icon = lv_label_create(title_cont);
		lv_label_set_text(icon, status_icon);
		/* ARR com cor branca/amarela, outros com cor original */
		lv_color_t icon_color = (strcmp(title_txt, "ARR") == 0) ? lv_color_hex(0xFFFFFF) : color;
		lv_obj_set_style_text_color(icon, icon_color, 0);
		lv_obj_set_style_text_font(icon, &lv_font_montserrat_12, 0);
	}

	/* Valor grande */
	lv_obj_t * v = lv_label_create(card);
	lv_label_set_text(v, value_txt);
	lv_obj_set_style_text_color(v, color, 0);
	lv_obj_set_style_text_font(v, &lv_font_montserrat_16, 0);

	/* Unidade pequena */
	lv_obj_t * u = lv_label_create(card);
	lv_label_set_text(u, unit_txt);
	lv_obj_set_style_text_color(u, lv_color_hex(0x888888), 0);
	lv_obj_set_style_text_font(u, &lv_font_montserrat_12, 0);

	return card;
}

/* Helper para cards do painel direito (detalhado) - retorna label de valor para monitoramento */
static lv_obj_t * create_right_card(lv_obj_t * parent,
							  const char * title_txt,
							  const char * primary_val,
							  const char * primary_unit,
							  lv_color_t primary_color,
							  const char * sec1_label,
							  const char * sec1_val,
							  const char * sec1_unit,
							  const char * sec2_label,
							  const char * sec2_val,
							  const char * sec2_unit,
							  monitor_card_t * mon_out)
{
	lv_obj_t * block = lv_obj_create(parent);
	lv_obj_set_size(block, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_clear_flag(block, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_color(block, lv_color_hex(0x0F0F0F), 0);
	lv_obj_set_style_bg_opa(block, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(block, 8, 0);
	lv_obj_set_style_border_width(block, 0, 0);
	lv_obj_set_style_pad_all(block, 8, 0);
	lv_obj_set_style_pad_gap(block, 4, 0);
	lv_obj_set_flex_flow(block, LV_FLEX_FLOW_COLUMN);

	/* Determinar tamanho do título e valor baseado no tipo */
	int is_st = (strcmp(title_txt, "ST") == 0);
	int is_main = (strcmp(title_txt, "ECG") == 0 || strcmp(title_txt, "SpO2") == 0);
	
	/* Container: título + ícone (se ECG) */
	lv_obj_t * title_cont = lv_obj_create(block);
	lv_obj_clear_flag(title_cont, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_opa(title_cont, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(title_cont, 0, 0);
	lv_obj_set_style_pad_all(title_cont, 0, 0);
	lv_obj_set_style_pad_gap(title_cont, 4, 0);
	lv_obj_set_flex_flow(title_cont, LV_FLEX_FLOW_ROW);

	/* Ícone (coração para ECG) */
	const char * icon = NULL;
	if(strcmp(title_txt, "ECG") == 0) {
		icon = "♥";
	}

	if(icon) {
		lv_obj_t * ico = lv_label_create(title_cont);
		lv_label_set_text(ico, icon);
		lv_obj_set_style_text_color(ico, primary_color, 0);
		lv_obj_set_style_text_font(ico, &lv_font_montserrat_16, 0);
		/* Capturar referência do ícone do coração */
		if(strcmp(title_txt, "ECG") == 0) {
			ecg_heart_icon = ico;
		}
	}

	lv_obj_t * title = lv_label_create(title_cont);
	lv_label_set_text(title, title_txt);
	lv_obj_set_style_text_color(title, lv_color_white(), 0);
	/* ST menor, outros normais */
	lv_obj_set_style_text_font(title, is_st ? &lv_font_montserrat_12 : &lv_font_montserrat_14, 0);

	/* Valor principal (grande) + unidade */
	lv_obj_t * primary_cont = lv_obj_create(block);
	lv_obj_clear_flag(primary_cont, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_opa(primary_cont, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(primary_cont, 0, 0);
	lv_obj_set_style_pad_all(primary_cont, 0, 0);
	lv_obj_set_style_pad_gap(primary_cont, 4, 0);
	lv_obj_set_flex_flow(primary_cont, LV_FLEX_FLOW_ROW);
	lv_obj_set_size(primary_cont, LV_SIZE_CONTENT, LV_SIZE_CONTENT);

	lv_obj_t * value = lv_label_create(primary_cont);
	lv_label_set_text(value, primary_val);
	lv_obj_set_style_text_color(value, primary_color, 0);
	/* ST muito pequeno, ECG/SpO2 grande, outros médios */
	if(is_st) {
		lv_obj_set_style_text_font(value, &lv_font_montserrat_18, 0);
	} else if(is_main) {
		lv_obj_set_style_text_font(value, &lv_font_montserrat_32, 0);
	} else {
		lv_obj_set_style_text_font(value, &lv_font_montserrat_24, 0);
	}

	if(primary_unit && primary_unit[0]) {
		lv_obj_t * unit = lv_label_create(primary_cont);
		lv_label_set_text(unit, primary_unit);
		lv_obj_set_style_text_color(unit, lv_color_white(), 0);
		/* Fonte pequena para unidade sempre */
		lv_obj_set_style_text_font(unit, &lv_font_montserrat_12, 0);
	}

	/* Tick animado para SpO2 */
	if(strcmp(title_txt, "SpO2") == 0) {
		lv_obj_t * tick = lv_label_create(primary_cont);
		lv_label_set_text(tick, "✓");
		lv_obj_set_style_text_color(tick, primary_color, 0);
		lv_obj_set_style_text_font(tick, &lv_font_montserrat_16, 0);
		spo2_tick_icon = tick;
	}

	/* Subinformações (RR, perfusão, etc) - menores para secundários */
	if(sec1_label && sec1_val) {
		lv_obj_t * s1 = lv_label_create(block);
		char buf1[64];
		if(sec1_unit && sec1_unit[0])
			lv_snprintf(buf1, sizeof(buf1), "%s: %s %s", sec1_label, sec1_val, sec1_unit);
		else
			lv_snprintf(buf1, sizeof(buf1), "%s: %s", sec1_label, sec1_val);
		lv_label_set_text(s1, buf1);
		lv_obj_set_style_text_color(s1, lv_color_hex(0xAAAAAA), 0);
		/* ST e outros com fonte pequena, ECG/SpO2 um pouco menor (12px) */
		lv_obj_set_style_text_font(s1, is_main ? &lv_font_montserrat_12 : &lv_font_montserrat_12, 0);
	}

	if(sec2_label && sec2_val) {
		lv_obj_t * s2 = lv_label_create(block);
		char buf2[64];
		if(sec2_unit && sec2_unit[0])
			lv_snprintf(buf2, sizeof(buf2), "%s: %s %s", sec2_label, sec2_val, sec2_unit);
		else
			lv_snprintf(buf2, sizeof(buf2), "%s: %s", sec2_label, sec2_val);
		lv_label_set_text(s2, buf2);
		lv_obj_set_style_text_color(s2, lv_color_hex(0xAAAAAA), 0);
		lv_obj_set_style_text_font(s2, is_main ? &lv_font_montserrat_12 : &lv_font_montserrat_12, 0);
	}

	/* Armazenar referências para monitoramento */
	if(mon_out) {
		mon_out->card = block;
		mon_out->value_label = value;
	}

	return block;
}

#define RIGHT_PANEL_W   260
#define BOTTOM_PANEL_H   62
#define TOP_BAR_H        60

static void toggle_to_b_event(lv_event_t * e)
{
	LV_UNUSED(e);
	lv_obj_t * scr_b = screen_monitor_b_create();
	lv_scr_load_anim(scr_b, LV_SCR_LOAD_ANIM_FADE_ON, 300, 0, true);
}

static void nav_btn_clicked_event(lv_event_t * e)
{
	lv_obj_t * btn = lv_event_get_target(e);
	lv_obj_t * cont = lv_obj_get_parent(btn);
	uint32_t cnt = lv_obj_get_child_cnt(cont);
	for(uint32_t j = 0; j < cnt; j++) {
		lv_obj_t * child = lv_obj_get_child(cont, j);
		if(child != btn && lv_obj_has_flag(child, LV_OBJ_FLAG_CHECKABLE)) {
			lv_obj_clear_state(child, LV_STATE_CHECKED);
		}
	}
	lv_obj_add_state(btn, LV_STATE_CHECKED);
}

lv_obj_t * screen_monitor_a_create(void)
{
	/* ================= DISPLAY RESOLUTION ================= */
	lv_display_t * disp = lv_display_get_default();
	int32_t sw = lv_display_get_horizontal_resolution(disp);
	int32_t sh = lv_display_get_vertical_resolution(disp);

	/* Constantes de layout (monitor 1240x800) */
	int32_t top_h = 60;
	int32_t divider_h = 2;
	int32_t bottom_h = 72;
	int32_t gap = 12;
	int32_t pad = 10;
	int32_t right_w = 260;
	int32_t left_w = sw - right_w;
	int32_t content_h = sh - top_h - divider_h - bottom_h;

	/* ================= SCREEN (ROOT CONTAINER) ================= */
	lv_obj_t * screen = lv_obj_create(NULL);
	lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
	lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);

	/* ================= TOP AREA (container principal) ================= */
	lv_obj_t * top_area = lv_obj_create(screen);
	lv_obj_set_size(top_area, sw, top_h);
	lv_obj_align(top_area, LV_ALIGN_TOP_LEFT, 0, 0);
	lv_obj_set_style_bg_color(top_area, lv_color_hex(0x000000), 0);
	lv_obj_set_style_bg_opa(top_area, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(top_area, 0, 0);
	lv_obj_set_style_radius(top_area, 0, 0);
	lv_obj_clear_flag(top_area, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_pad_left(top_area, 10, 0);
	lv_obj_set_style_pad_right(top_area, 10, 0);
	lv_obj_set_style_pad_top(top_area, 4, 0);
	lv_obj_set_style_pad_bottom(top_area, 2, 0);
	lv_obj_set_style_pad_gap(top_area, 0, 0);
	lv_obj_set_flex_flow(top_area, LV_FLEX_FLOW_COLUMN);

	/* -------- LINHA 1: row_status (34px) -------- */
	lv_obj_t * row_status = lv_obj_create(top_area);
	lv_obj_set_size(row_status, lv_pct(100), 34);
	lv_obj_clear_flag(row_status, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_opa(row_status, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(row_status, 0, 0);
	lv_obj_set_style_pad_all(row_status, 0, 0);
	lv_obj_set_style_pad_gap(row_status, 8, 0);
	lv_obj_set_flex_flow(row_status, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(row_status, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	/* (A) Hora */
	lv_obj_t * lbl_time = lv_label_create(row_status);
	lv_label_set_text(lbl_time, "17:46");
	lv_obj_set_style_text_color(lbl_time, lv_color_hex(0xFFFFFF), 0);
	lv_obj_set_style_text_font(lbl_time, &lv_font_montserrat_14, 0);

	/* (B) Badge "PI" (amarelo) */
	lv_obj_t * chip_pi = lv_obj_create(row_status);
	lv_obj_set_size(chip_pi, LV_SIZE_CONTENT, 22);
	lv_obj_clear_flag(chip_pi, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_color(chip_pi, lv_color_hex(0xFFD400), 0);
	lv_obj_set_style_bg_opa(chip_pi, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(chip_pi, 6, 0);
	lv_obj_set_style_pad_hor(chip_pi, 8, 0);
	lv_obj_set_style_pad_ver(chip_pi, 2, 0);
	lv_obj_set_style_border_width(chip_pi, 0, 0);
	lv_obj_t * lbl_pi = lv_label_create(chip_pi);
	lv_label_set_text(lbl_pi, "PI");
	lv_obj_set_style_text_color(lbl_pi, lv_color_hex(0x000000), 0);
	lv_obj_set_style_text_font(lbl_pi, &lv_font_montserrat_12, 0);

	/* (C) "Transdutor nao zerado" */
	lv_obj_t * lbl_transducer = lv_label_create(row_status);
	lv_label_set_text(lbl_transducer, "Transdutor nao zerado");
	lv_obj_set_style_text_color(lbl_transducer, lv_color_hex(0xFFD400), 0);
	lv_obj_set_style_text_font(lbl_transducer, &lv_font_montserrat_12, 0);

	/* (D) "Canal 2" */
	lv_obj_t * lbl_canal = lv_label_create(row_status);
	lv_label_set_text(lbl_canal, "Canal 2");
	lv_obj_set_style_text_color(lbl_canal, lv_color_hex(0xFFD400), 0);
	lv_obj_set_style_text_font(lbl_canal, &lv_font_montserrat_12, 0);

	/* (E) Chip sino + "2/2" */
	lv_obj_t * chip_alarm = lv_obj_create(row_status);
	lv_obj_set_size(chip_alarm, LV_SIZE_CONTENT, 22);
	lv_obj_clear_flag(chip_alarm, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_color(chip_alarm, lv_color_hex(0x000000), 0);
	lv_obj_set_style_bg_opa(chip_alarm, LV_OPA_20, 0);
	lv_obj_set_style_radius(chip_alarm, 8, 0);
	lv_obj_set_style_border_width(chip_alarm, 1, 0);
	lv_obj_set_style_border_color(chip_alarm, lv_color_hex(0x7A7A7A), 0);
	lv_obj_set_style_pad_hor(chip_alarm, 8, 0);
	lv_obj_set_style_pad_ver(chip_alarm, 2, 0);
	lv_obj_set_style_pad_gap(chip_alarm, 6, 0);
	lv_obj_set_flex_flow(chip_alarm, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(chip_alarm, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	lv_obj_t * lbl_bell_icon = lv_label_create(chip_alarm);
	lv_label_set_text(lbl_bell_icon, LV_SYMBOL_BELL);
	lv_obj_set_style_text_color(lbl_bell_icon, lv_color_hex(0xFFFFFF), 0);
	lv_obj_set_style_text_font(lbl_bell_icon, &lv_font_montserrat_12, 0);

	lv_obj_t * lbl_alarm_count = lv_label_create(chip_alarm);
	lv_label_set_text(lbl_alarm_count, "2/2");
	lv_obj_set_style_text_color(lbl_alarm_count, lv_color_hex(0xFFFFFF), 0);
	lv_obj_set_style_text_font(lbl_alarm_count, &lv_font_montserrat_12, 0);

	/* (F) Spacer flex (empurra baterias pra direita) */
	lv_obj_t * spacer_status = lv_obj_create(row_status);
	lv_obj_set_size(spacer_status, 1, 1);
	lv_obj_set_style_bg_opa(spacer_status, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(spacer_status, 0, 0);
	lv_obj_set_flex_grow(spacer_status, 1);

	/* (G) Sino amarelo separado (opcional) */
	lv_obj_t * lbl_bell_warn = lv_label_create(row_status);
	lv_label_set_text(lbl_bell_warn, LV_SYMBOL_BELL);
	lv_obj_set_style_text_color(lbl_bell_warn, lv_color_hex(0xFFD400), 0);
	lv_obj_set_style_text_font(lbl_bell_warn, &lv_font_montserrat_14, 0);

	/* (H) Baterias 1 e 2 (verde) */
	lv_obj_t * lbl_batt1 = lv_label_create(row_status);
	lv_label_set_text(lbl_batt1, LV_SYMBOL_BATTERY_FULL " 1");
	lv_obj_set_style_text_color(lbl_batt1, lv_color_hex(0x00FF66), 0);
	lv_obj_set_style_text_font(lbl_batt1, &lv_font_montserrat_12, 0);

	lv_obj_t * lbl_batt2 = lv_label_create(row_status);
	lv_label_set_text(lbl_batt2, LV_SYMBOL_BATTERY_FULL " 2");
	lv_obj_set_style_text_color(lbl_batt2, lv_color_hex(0x00FF66), 0);
	lv_obj_set_style_text_font(lbl_batt2, &lv_font_montserrat_12, 0);

	/* -------- LINHA 2: row_patient (22px) -------- */
	lv_obj_t * row_patient = lv_obj_create(top_area);
	lv_obj_set_size(row_patient, lv_pct(100), 22);
	lv_obj_clear_flag(row_patient, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_opa(row_patient, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(row_patient, 0, 0);
	lv_obj_set_style_pad_all(row_patient, 0, 0);
	lv_obj_set_style_pad_gap(row_patient, 6, 0);
	lv_obj_set_flex_flow(row_patient, LV_FLEX_FLOW_ROW);
	lv_obj_set_flex_align(row_patient, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);

	/* Paciente (esquerda) */
	lv_obj_t * lbl_patient = lv_label_create(row_patient);
	lv_label_set_text(lbl_patient, "Paciente 57 - Novo Paciente");
	lv_obj_set_style_text_color(lbl_patient, lv_color_hex(0xD0D0D0), 0);
	lv_obj_set_style_text_font(lbl_patient, &lv_font_montserrat_12, 0);

	/* Spacer para empurrar ADULTO pra direita */
	lv_obj_t * spacer_patient = lv_obj_create(row_patient);
	lv_obj_set_size(spacer_patient, 1, 1);
	lv_obj_set_style_bg_opa(spacer_patient, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(spacer_patient, 0, 0);
	lv_obj_set_flex_grow(spacer_patient, 1);

	/* ADULTO (direita) */
	lv_obj_t * lbl_adult = lv_label_create(row_patient);
	lv_label_set_text(lbl_adult, "ADULTO");
	lv_obj_set_style_text_color(lbl_adult, lv_color_hex(0xA0A0A0), 0);
	lv_obj_set_style_text_font(lbl_adult, &lv_font_montserrat_12, 0);

	/* ================= DIVIDER (separador topo/curvas) ================= */
	lv_obj_t * divider = lv_obj_create(screen);
	lv_obj_set_size(divider, sw, divider_h);
	lv_obj_align(divider, LV_ALIGN_TOP_LEFT, 0, top_h);
	lv_obj_clear_flag(divider, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_color(divider, lv_color_hex(0x2B2B2B), 0);
	lv_obj_set_style_bg_opa(divider, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(divider, 0, 0);
	lv_obj_set_style_radius(divider, 0, 0);

	/* ================= CONTENT ================= */
	lv_obj_t * content = lv_obj_create(screen);
	lv_obj_set_size(content, sw, content_h);
	lv_obj_align(content, LV_ALIGN_TOP_LEFT, 0, top_h + divider_h);
	lv_obj_set_style_bg_opa(content, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(content, 0, 0);
	lv_obj_clear_flag(content, LV_OBJ_FLAG_SCROLLABLE);

	/* ================= CURVES AREA (CONTAINER) ================= */
	lv_obj_t * left_area = lv_obj_create(content);
	lv_obj_set_size(left_area, left_w, content_h);
	lv_obj_align(left_area, LV_ALIGN_LEFT_MID, 0, 0);
	/* left_area styles */
	lv_obj_set_style_bg_opa(left_area, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(left_area, 0, 0);
	lv_obj_clear_flag(left_area, LV_OBJ_FLAG_SCROLLABLE);

	/* Curvas empilhadas (Flex coluna) */
	lv_obj_set_flex_flow(left_area, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_all(left_area, 8, 0);
	lv_obj_set_style_pad_gap(left_area, 8, 0);

	/* 6 curvas com altura proporcional */
	int32_t usable_h = content_h - (8 * 7) - (8 * 2);
	int32_t h_curve = usable_h / 6;

	/* Cores das curvas */
	lv_color_t color_dii = lv_color_hex(0x00FF00);   /* Verde vivo */
	lv_color_t color_spo2 = lv_color_hex(0x4FC3FF);  /* Azul claro */
	lv_color_t color_pi = lv_color_hex(0xFF8C00);    /* Laranja */
	lv_color_t color_resp = lv_color_hex(0xC45CFF);  /* Roxo */
	lv_color_t color_etco2 = lv_color_hex(0x3B6BFF); /* Azul escuro */

	/* 1. dII (verde) - picos frequentes (ECG) */
	(void)create_stacked_chart(left_area, "dII", color_dii, h_curve, "25,0", "mm/s", 30, 8);

	/* 2. SpO2 (azul claro) - picos ocasionais */
	(void)create_stacked_chart(left_area, "SpO2", color_spo2, h_curve, "25", "mm/s", 15, 12);

	/* 3. PI 1 (laranja) - picos moderados */
	(void)create_stacked_chart(left_area, "PI 1", color_pi, h_curve, "25,0", "mm/s", 25, 10);

	/* 4. PI 2 (laranja) - picos menos frequentes */
	(void)create_stacked_chart(left_area, "PI 2", color_pi, h_curve, "25,0", "mm/s", 20, 15);

	/* Gap entre grupos */
	lv_obj_t * gap_spacer = lv_obj_create(left_area);
	lv_obj_set_size(gap_spacer, 1, 8);
	lv_obj_set_style_bg_opa(gap_spacer, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(gap_spacer, 0, 0);

	/* 5. RESP (roxo) - picos lentos e suaves */
	(void)create_stacked_chart(left_area, "RESP", color_resp, h_curve, "125", "mm/s", 18, 20);

	/* 6. EtCO2 (azul escuro) - picos regulares */
	(void)create_stacked_chart(left_area, "EtCO2", color_etco2, h_curve, "125", "mm/s", 22, 12);

	/* ================= MINI CARDS (BOTTOM LEFT) ================= */
	lv_obj_t * footer_cont = lv_obj_create(left_area);
	lv_obj_set_size(footer_cont, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_clear_flag(footer_cont, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_opa(footer_cont, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(footer_cont, 0, 0);
	lv_obj_set_style_pad_all(footer_cont, 4, 0);
	lv_obj_set_style_pad_gap(footer_cont, 4, 0);
	lv_obj_set_flex_flow(footer_cont, LV_FLEX_FLOW_ROW);

	int32_t mini_w = (left_w - 8 - 12) / 4;  /* Padding 4+4, gap 4*3 */

	/* RESP (verde) com check */
	(void)create_mini_card(footer_cont, "RESP", "18", "rpm", lv_color_hex(0x60FF60), mini_w, 42, LV_SYMBOL_OK);

	/* TEMP 1 (amarelo) com check */
	(void)create_mini_card(footer_cont, "TEMP1", "36.5", "°C", lv_color_hex(0xFFD400), mini_w, 42, LV_SYMBOL_OK);

	/* TEMP 2 (amarelo) com check */
	(void)create_mini_card(footer_cont, "TEMP2", "36.8", "°C", lv_color_hex(0xFFD400), mini_w, 42, LV_SYMBOL_OK);

	/* ARR (branco/amarelo) com pausa */
	(void)create_mini_card(footer_cont, "ARR", "0", "evt", lv_color_hex(0xFFFFFF), mini_w, 42, LV_SYMBOL_PAUSE);
	lv_obj_t * right_panel = lv_obj_create(content);
	lv_obj_set_size(right_panel, right_w, content_h);
	lv_obj_align(right_panel, LV_ALIGN_RIGHT_MID, 0, 0);
	lv_obj_set_flex_grow(right_panel, 0);
	lv_obj_set_style_bg_color(right_panel, lv_color_hex(0x101010), 0);
	lv_obj_set_style_bg_opa(right_panel, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(right_panel, 0, 0);
	lv_obj_clear_flag(right_panel, LV_OBJ_FLAG_SCROLLABLE);

	/* Blocos de números grandes (Flex coluna) */
	lv_obj_set_flex_flow(right_panel, LV_FLEX_FLOW_COLUMN);
	int32_t rp_pad = 10;
	int32_t rp_gap = 10;
	lv_obj_set_style_pad_all(right_panel, rp_pad, 0);
	lv_obj_set_style_pad_gap(right_panel, rp_gap, 0);

	/* Cards no painel direito: ST, ECG, SpO2, PI, CO2 */
	int32_t rp_usable = content_h - (rp_pad * 2) - (rp_gap * 4);
	int32_t rp_card_h = rp_usable / 5;
	lv_obj_t *c;
	c = create_right_card(right_panel, "ST", "0.1", "mV", lv_color_hex(0x00FF00), "Lead", "II", NULL, "Filtro", "50Hz", NULL, NULL);
	lv_obj_set_size(c, lv_pct(100), rp_card_h);
	
	/* ECG: 60-100 bpm normal */
	c = create_right_card(right_panel, "ECG", "72", "bpm", lv_color_hex(0x00FF00), "RR", "830", "ms", "Filtro", "Monitor", NULL, &ecg_monitor);
	lv_obj_set_size(c, lv_pct(100), rp_card_h);
	ecg_monitor.normal_color = lv_color_hex(0x00FF00);
	ecg_monitor.alarm_color = lv_color_hex(0xFF3B30);
	ecg_monitor.min_value = 60;
	ecg_monitor.max_value = 100;
	ecg_monitor.current_value = 72;
	
	/* SpO2: >90% normal */
	c = create_right_card(right_panel, "SpO2", "98", "%", lv_color_hex(0x3FA9F5), "Perf", "85", "%", "PI", "4.0", NULL, &spo2_monitor);
	lv_obj_set_size(c, lv_pct(100), rp_card_h);
	spo2_monitor.normal_color = lv_color_hex(0x3FA9F5);
	spo2_monitor.alarm_color = lv_color_hex(0xFF3B30);
	spo2_monitor.min_value = 90;
	spo2_monitor.max_value = 100;
	spo2_monitor.current_value = 98;
	
	/* PI: 100-150 mmHg normal */
	c = create_right_card(right_panel, "PI", "120/80", "mmHg", lv_color_hex(0xFF8C00), "MAP", "93", "mmHg", "ALM", "PANI", NULL, &pi_monitor);
	lv_obj_set_size(c, lv_pct(100), rp_card_h);
	pi_monitor.normal_color = lv_color_hex(0xFF8C00);
	pi_monitor.alarm_color = lv_color_hex(0xFF3B30);
	pi_monitor.min_value = 90;
	pi_monitor.max_value = 160;
	pi_monitor.current_value = 120;
	
	/* CO2: 35-45 mmHg normal */
	c = create_right_card(right_panel, "CO2", "35", "mmHg", lv_color_hex(0xFFD400), "EtCO2", "42", "mmHg", "FiCO2", "2", "%", &co2_monitor);
	lv_obj_set_size(c, lv_pct(100), rp_card_h);
	co2_monitor.normal_color = lv_color_hex(0xFFD400);
	co2_monitor.alarm_color = lv_color_hex(0xFF3B30);
	co2_monitor.min_value = 35;
	co2_monitor.max_value = 45;
	co2_monitor.current_value = 35;

	/* Criar timer para animar alarmes (blink) */
	if(!alarm_blink_timer) {
		alarm_blink_timer = lv_timer_create(alarm_blink_cb, 500, NULL);
	}

	/* Criar timer para animar coração e tick do SpO2 */
	if(!heartbeat_timer) {
		heartbeat_timer = lv_timer_create(heartbeat_anim_cb, 200, NULL);
	}

	/* Criar timer para atualizar curvas com picos variáveis */
	if(!curve_update_timer) {
		printf("[DEBUG] Criando curve_update_timer com intervalo %d ms\n", CURVE_TIMER_MS);
		curve_update_timer = lv_timer_create(curve_update_timer_cb, CURVE_TIMER_MS, NULL);
	}

	/* ================= BOTTOM PANEL (CONTAINER) ================= */
	lv_obj_t * bottom_panel = lv_obj_create(screen);
	lv_obj_set_size(bottom_panel, sw, bottom_h);
	lv_obj_align(bottom_panel, LV_ALIGN_BOTTOM_LEFT, 0, 0);
	/* Fundo cinza escuro */
	lv_obj_set_style_bg_color(bottom_panel, lv_color_hex(0x2A2A2A), 0);
	lv_obj_set_style_bg_opa(bottom_panel, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(bottom_panel, 0, 0);
	lv_obj_clear_flag(bottom_panel, LV_OBJ_FLAG_SCROLLABLE);

	/* Layout flex com spacer para empurrar toggle (A/B) à direita */
	lv_obj_set_flex_flow(bottom_panel, LV_FLEX_FLOW_ROW);
	lv_obj_set_style_pad_all(bottom_panel, 4, 0);
	lv_obj_set_style_pad_gap(bottom_panel, 2, 0);

	/* Spacer para empurrar toggle à direita */
	lv_obj_t * spacer = lv_obj_create(bottom_panel);
	lv_obj_set_size(spacer, 1, 1);
	lv_obj_set_style_bg_opa(spacer, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(spacer, 0, 0);
	lv_obj_set_flex_grow(spacer, 1);

	/* Pequeno botão para alternar A->B */
	lv_obj_t * toggle = lv_btn_create(bottom_panel);
	lv_obj_set_size(toggle, 48, 48);
	lv_obj_set_style_bg_color(toggle, lv_color_hex(0x3A3A3A), 0);
	lv_obj_set_style_bg_opa(toggle, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(toggle, 4, 0);
	lv_obj_set_style_border_width(toggle, 0, 0);
	lv_obj_add_event_cb(toggle, toggle_to_b_event, LV_EVENT_CLICKED, NULL);

	lv_obj_t * tlabel = lv_label_create(toggle);
	lv_label_set_text(tlabel, "A/B");
	lv_obj_set_style_text_color(tlabel, lv_color_white(), 0);
	lv_obj_set_style_text_font(tlabel, &lv_font_montserrat_12, 0);

	return screen;
}
