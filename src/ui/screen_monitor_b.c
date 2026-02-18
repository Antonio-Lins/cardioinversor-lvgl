#include "screen_monitor_b.h"
#include "screen_monitor_a.h"
#include "lvgl/lvgl.h"

/* Helper para cards numericos (titulo, valor grande, secundarios) */
static lv_obj_t * create_num_card(lv_obj_t * parent,
							const char * title_txt,
							const char * primary_val,
							const char * primary_unit,
							lv_color_t primary_color,
							const char * sec1_label,
							const char * sec1_val,
							const char * sec1_unit,
							const char * sec2_label,
							const char * sec2_val,
							const char * sec2_unit)
{
	lv_obj_t * block = lv_obj_create(parent);
	lv_obj_set_size(block, lv_pct(100), LV_SIZE_CONTENT);
	lv_obj_clear_flag(block, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_color(block, lv_color_hex(0x151515), 0);
	lv_obj_set_style_bg_opa(block, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(block, 8, 0);
	lv_obj_set_style_border_width(block, 0, 0);
	lv_obj_set_style_pad_all(block, 8, 0);
	lv_obj_set_style_pad_gap(block, 6, 0);
	lv_obj_set_flex_flow(block, LV_FLEX_FLOW_COLUMN);

	lv_obj_t * title = lv_label_create(block);
	lv_label_set_text(title, title_txt);
	lv_obj_set_style_text_color(title, lv_color_white(), 0);
	lv_obj_set_style_text_font(title, &lv_font_montserrat_16, 0);

	lv_obj_t * primary_cont = lv_obj_create(block);
	lv_obj_clear_flag(primary_cont, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_bg_opa(primary_cont, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(primary_cont, 0, 0);
	lv_obj_set_style_pad_all(primary_cont, 0, 0);
	lv_obj_set_style_pad_gap(primary_cont, 6, 0);
	lv_obj_set_flex_flow(primary_cont, LV_FLEX_FLOW_ROW);
	lv_obj_set_size(primary_cont, LV_SIZE_CONTENT, LV_SIZE_CONTENT);

	lv_obj_t * value = lv_label_create(primary_cont);
	lv_label_set_text(value, primary_val);
	lv_obj_set_style_text_color(value, primary_color, 0);
	lv_obj_set_style_text_font(value, &lv_font_montserrat_32, 0);

	if(primary_unit && primary_unit[0]) {
		lv_obj_t * unit = lv_label_create(primary_cont);
		lv_label_set_text(unit, primary_unit);
		lv_obj_set_style_text_color(unit, lv_color_white(), 0);
		lv_obj_set_style_text_font(unit, &lv_font_montserrat_16, 0);
	}

	if(sec1_label && sec1_val) {
		lv_obj_t * s1 = lv_label_create(block);
		char buf1[64];
		if(sec1_unit && sec1_unit[0])
			lv_snprintf(buf1, sizeof(buf1), "%s: %s %s", sec1_label, sec1_val, sec1_unit);
		else
			lv_snprintf(buf1, sizeof(buf1), "%s: %s", sec1_label, sec1_val);
		lv_label_set_text(s1, buf1);
		lv_obj_set_style_text_color(s1, lv_color_white(), 0);
		lv_obj_set_style_text_font(s1, &lv_font_montserrat_16, 0);
	}

	if(sec2_label && sec2_val) {
		lv_obj_t * s2 = lv_label_create(block);
		char buf2[64];
		if(sec2_unit && sec2_unit[0])
			lv_snprintf(buf2, sizeof(buf2), "%s: %s %s", sec2_label, sec2_val, sec2_unit);
		else
			lv_snprintf(buf2, sizeof(buf2), "%s: %s", sec2_label, sec2_val);
		lv_label_set_text(s2, buf2);
		lv_obj_set_style_text_color(s2, lv_color_white(), 0);
		lv_obj_set_style_text_font(s2, &lv_font_montserrat_16, 0);
	}
	return block;
}

#define BOTTOM_PANEL_H   80
#define TOP_BAR_H        56

static void toggle_to_a_event(lv_event_t * e)
{
	LV_UNUSED(e);
	lv_obj_t * scr_a = screen_monitor_a_create();
	lv_scr_load_anim(scr_a, LV_SCR_LOAD_ANIM_FADE_ON, 300, 0, true);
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

lv_obj_t * screen_monitor_b_create(void)
{
	/* ================= DISPLAY RESOLUTION ================= */
	lv_display_t * disp = lv_display_get_default();
	int32_t sw = lv_display_get_horizontal_resolution(disp);
	int32_t sh = lv_display_get_vertical_resolution(disp);

	/* Dimensoes proporcionais */
	int32_t top_bar_h = (int32_t)(sh * 0.08f);
	int32_t bottom_bar_h = (int32_t)(sh * 0.10f);
	int32_t content_h = sh - top_bar_h - bottom_bar_h;

	/* ================= SCREEN (ROOT CONTAINER) ================= */
		lv_obj_t * screen = lv_obj_create(NULL);
		lv_obj_clear_flag(screen, LV_OBJ_FLAG_SCROLLABLE);
		lv_obj_set_style_bg_color(screen, lv_color_black(), 0);
		lv_obj_set_style_bg_opa(screen, LV_OPA_COVER, 0);
		/* Root usa Flex coluna */
		lv_obj_set_flex_flow(screen, LV_FLEX_FLOW_COLUMN);
		lv_obj_set_style_pad_all(screen, 0, 0);
		lv_obj_set_style_pad_gap(screen, 0, 0);

	/* ================= TOP INFO BAR ================= */
	lv_obj_t * top_bar = lv_obj_create(screen);
	lv_obj_set_width(top_bar, lv_pct(100));
	lv_obj_set_height(top_bar, top_bar_h);
	lv_obj_set_style_bg_color(top_bar, lv_color_hex(0x111111), 0);
	lv_obj_set_style_bg_opa(top_bar, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(top_bar, 0, 0);
	lv_obj_clear_flag(top_bar, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_style_pad_all(top_bar, 8, 0);
	lv_obj_set_style_pad_gap(top_bar, 12, 0);
	lv_obj_set_flex_flow(top_bar, LV_FLEX_FLOW_ROW);

	lv_obj_t * lbl_patient = lv_label_create(top_bar);
	lv_label_set_text(lbl_patient, "Paciente: Joao");
	lv_obj_set_style_text_color(lbl_patient, lv_color_white(), 0);
	lv_obj_set_style_text_font(lbl_patient, &lv_font_montserrat_20, 0);

	lv_obj_t * lbl_ptype = lv_label_create(top_bar);
	lv_label_set_text(lbl_ptype, "Tipo: Adulto");
	lv_obj_set_style_text_color(lbl_ptype, lv_color_white(), 0);
	lv_obj_set_style_text_font(lbl_ptype, &lv_font_montserrat_20, 0);

	lv_obj_t * lbl_status = lv_label_create(top_bar);
	lv_label_set_text(lbl_status, LV_SYMBOL_OK " Estavel");
	lv_obj_set_style_text_color(lbl_status, lv_color_hex(0x60FF60), 0);
	lv_obj_set_style_text_font(lbl_status, &lv_font_montserrat_20, 0);

	lv_obj_t * spacer_top = lv_obj_create(top_bar);
	lv_obj_set_size(spacer_top, 1, 1);
	lv_obj_set_style_bg_opa(spacer_top, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(spacer_top, 0, 0);
	lv_obj_set_flex_grow(spacer_top, 1);

	lv_obj_t * lbl_messages = lv_label_create(top_bar);
	lv_label_set_text(lbl_messages, LV_SYMBOL_ENVELOPE " 2");
	lv_obj_set_style_text_color(lbl_messages, lv_color_white(), 0);
	lv_obj_set_style_text_font(lbl_messages, &lv_font_montserrat_20, 0);

	lv_obj_t * lbl_alarms = lv_label_create(top_bar);
	lv_label_set_text(lbl_alarms, LV_SYMBOL_BELL " 1");
	lv_obj_set_style_text_color(lbl_alarms, lv_color_hex(0xFFD040), 0);
	lv_obj_set_style_text_font(lbl_alarms, &lv_font_montserrat_20, 0);

	lv_obj_t * lbl_batt = lv_label_create(top_bar);
	lv_label_set_text(lbl_batt, LV_SYMBOL_BATTERY_FULL " 95%");
	lv_obj_set_style_text_color(lbl_batt, lv_color_white(), 0);
	lv_obj_set_style_text_font(lbl_batt, &lv_font_montserrat_20, 0);

	lv_obj_t * lbl_date = lv_label_create(top_bar);
	lv_label_set_text(lbl_date, "04/02/2026");
	lv_obj_set_style_text_color(lbl_date, lv_color_white(), 0);
	lv_obj_set_style_text_font(lbl_date, &lv_font_montserrat_20, 0);

	lv_obj_t * lbl_time = lv_label_create(top_bar);
	lv_label_set_text(lbl_time, "12:34");
	lv_obj_set_style_text_color(lbl_time, lv_color_white(), 0);
	lv_obj_set_style_text_font(lbl_time, &lv_font_montserrat_20, 0);

	/* ================= MAIN NUMERIC PANEL ================= */
	lv_obj_t * main_panel = lv_obj_create(screen);
	lv_obj_set_width(main_panel, lv_pct(100));
	lv_obj_set_height(main_panel, content_h);
	lv_obj_set_flex_grow(main_panel, 0);
	lv_obj_set_style_bg_color(main_panel, lv_color_hex(0x0A0A0A), 0);
	lv_obj_set_style_bg_opa(main_panel, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(main_panel, 0, 0);
	lv_obj_clear_flag(main_panel, LV_OBJ_FLAG_SCROLLABLE);
	lv_obj_set_flex_flow(main_panel, LV_FLEX_FLOW_COLUMN);
	lv_obj_set_style_pad_all(main_panel, 8, 0);
	lv_obj_set_style_pad_gap(main_panel, 8, 0);

	/* Cards numericos conforme manual */
	int32_t card_h = content_h / 12;
	lv_obj_t *cb;
	cb = create_num_card(main_panel, "ECG", "72", "bpm", lv_color_hex(0x00FF00), "RR", "830", "ms", NULL, NULL, NULL);
	lv_obj_set_style_min_height(cb, card_h, 0);
	cb = create_num_card(main_panel, "SpO2", "98", "%", lv_color_hex(0x00E0FF), NULL, NULL, NULL, NULL, NULL, NULL);
	lv_obj_set_style_min_height(cb, card_h, 0);
	cb = create_num_card(main_panel, "PI1", "120/80", "mmHg", lv_color_hex(0xFFD040), "MAP", "93", "mmHg", NULL, NULL, NULL);
	lv_obj_set_style_min_height(cb, card_h, 0);
	cb = create_num_card(main_panel, "PI2", "115/75", "mmHg", lv_color_hex(0xFFD040), "MAP", "88", "mmHg", NULL, NULL, NULL);
	lv_obj_set_style_min_height(cb, card_h, 0);
	cb = create_num_card(main_panel, "CO2", "35", "mmHg", lv_color_hex(0xFFD040), "FiCO2", "2", "mmHg", NULL, NULL, NULL);
	lv_obj_set_style_min_height(cb, card_h, 0);
	cb = create_num_card(main_panel, "PANI", "120/80", "mmHg", lv_color_hex(0xFFFF00), "MAP", "93", "mmHg", NULL, NULL, NULL);
	lv_obj_set_style_min_height(cb, card_h, 0);
	cb = create_num_card(main_panel, "ST", "0.1", "mV", lv_color_hex(0x00FF00), "Lead", "II", NULL, NULL, NULL, NULL);
	lv_obj_set_style_min_height(cb, card_h, 0);
	cb = create_num_card(main_panel, "ARR", "0", "evt", lv_color_hex(0xFFD040), NULL, NULL, NULL, NULL, NULL, NULL);
	lv_obj_set_style_min_height(cb, card_h, 0);
	cb = create_num_card(main_panel, "RESP", "18", "rpm", lv_color_hex(0x60FF60), NULL, NULL, NULL, NULL, NULL, NULL);
	lv_obj_set_style_min_height(cb, card_h, 0);
	cb = create_num_card(main_panel, "DT", "0.3", "C", lv_color_hex(0x00E0FF), NULL, NULL, NULL, NULL, NULL, NULL);
	lv_obj_set_style_min_height(cb, card_h, 0);
	cb = create_num_card(main_panel, "TEMP 1", "36.5", "C", lv_color_hex(0xFFA000), NULL, NULL, NULL, NULL, NULL, NULL);
	lv_obj_set_style_min_height(cb, card_h, 0);
	cb = create_num_card(main_panel, "TEMP 2", "36.8", "C", lv_color_hex(0x00E0FF), NULL, NULL, NULL, NULL, NULL, NULL);
	lv_obj_set_style_min_height(cb, card_h, 0);


	/* ================= BOTTOM PANEL (CONTAINER) ================= */
	lv_obj_t * bottom_panel = lv_obj_create(screen);
	lv_obj_set_width(bottom_panel, lv_pct(100));
	lv_obj_set_height(bottom_panel, bottom_bar_h);
	lv_obj_align(bottom_panel, LV_ALIGN_BOTTOM_LEFT, 0, 0);
	lv_obj_set_style_bg_color(bottom_panel, lv_color_hex(0x080808), 0);
	lv_obj_set_style_bg_opa(bottom_panel, LV_OPA_COVER, 0);
	lv_obj_set_style_border_width(bottom_panel, 0, 0);
	lv_obj_clear_flag(bottom_panel, LV_OBJ_FLAG_SCROLLABLE);

	/* Botões de navegação + Toggle (Flex linha) */
	lv_obj_set_flex_flow(bottom_panel, LV_FLEX_FLOW_ROW);
	lv_obj_set_style_pad_all(bottom_panel, 8, 0);
	lv_obj_set_style_pad_gap(bottom_panel, 8, 0);

	const char * tabs[] = {"ECG", "SpO2", "PA", "Config"};
	for(int i = 0; i < 4; i++) {
		lv_obj_t * btn = lv_btn_create(bottom_panel);
		lv_obj_set_flex_grow(btn, 1);
		lv_obj_set_size(btn, LV_SIZE_CONTENT, 48);
		lv_obj_set_style_bg_color(btn, lv_color_hex(0x202020), 0);
		lv_obj_set_style_bg_color(btn, lv_color_hex(0x3070FF), LV_STATE_CHECKED);
		lv_obj_set_style_bg_opa(btn, LV_OPA_COVER, 0);
		lv_obj_set_style_radius(btn, 6, 0);
		lv_obj_set_style_border_width(btn, 0, 0);
		lv_obj_add_flag(btn, LV_OBJ_FLAG_CHECKABLE);

		lv_obj_t * label = lv_label_create(btn);
		lv_label_set_text(label, tabs[i]);
		lv_obj_set_style_text_color(label, lv_color_white(), 0);
		lv_obj_set_style_text_font(label, &lv_font_montserrat_20, 0);

		/* Evento de seleção */
		lv_obj_add_event_cb(btn, nav_btn_clicked_event, LV_EVENT_CLICKED, NULL);
	}

	/* Spacer para empurrar toggle à direita */
	lv_obj_t * spacer = lv_obj_create(bottom_panel);
	lv_obj_set_size(spacer, 1, 1);
	lv_obj_set_style_bg_opa(spacer, LV_OPA_TRANSP, 0);
	lv_obj_set_style_border_width(spacer, 0, 0);
	lv_obj_set_flex_grow(spacer, 1);

	/* Pequeno botão para alternar B->A (ícone) */
	lv_obj_t * toggle = lv_btn_create(bottom_panel);
	lv_obj_set_size(toggle, 48, 48);
	lv_obj_set_style_bg_color(toggle, lv_color_hex(0x404040), 0);
	lv_obj_set_style_bg_opa(toggle, LV_OPA_COVER, 0);
	lv_obj_set_style_radius(toggle, 6, 0);
	lv_obj_set_style_border_width(toggle, 0, 0);
	lv_obj_add_event_cb(toggle, toggle_to_a_event, LV_EVENT_CLICKED, NULL);

	lv_obj_t * tlabel = lv_label_create(toggle);
	lv_label_set_text(tlabel, "A/B");
	lv_obj_set_style_text_color(tlabel, lv_color_white(), 0);
	lv_obj_set_style_text_font(tlabel, &lv_font_montserrat_20, 0);

	return screen;
}
