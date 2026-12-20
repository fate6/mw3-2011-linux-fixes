#ifndef MW3FIX_UI_H
#define MW3FIX_UI_H

#ifdef __cplusplus
extern "C" {
#endif

void mw3fix_ui_separator_text(const char *label);
void mw3fix_ui_text(const char *text);
void mw3fix_ui_text_disabled(const char *text);
void mw3fix_ui_text_wrapped(const char *text);
int mw3fix_ui_checkbox(const char *label, int *value);
int mw3fix_ui_combo(const char *label, int *current, const char *const *items, int count);
int mw3fix_ui_button(const char *label);
int mw3fix_ui_slider_int(const char *label, int *value, int min_value, int max_value,
                         const char *fmt);
void mw3fix_ui_same_line(void);
void mw3fix_ui_tooltip(const char *text);
void mw3fix_ui_set_next_item_width(float width);
void mw3fix_ui_begin_child(const char *id, float width, float height);
void mw3fix_ui_end_child(void);
void mw3fix_ui_begin_disabled(int disabled);
void mw3fix_ui_end_disabled(void);
void mw3fix_ui_push_id(int id);
void mw3fix_ui_pop_id(void);

#ifdef __cplusplus
}
#endif

#endif
