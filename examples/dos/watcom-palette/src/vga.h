/* VGA routines for mode 13h */
#ifndef VGA_H
#define VGA_H

#define TEXT_COLOR 255 /* outside the rotation (1..254) */

void video_mode(unsigned char mode);
void wait_retrace(void);
void make_palette(void);
void rotate_palette(unsigned char phase);
void draw_background(void);
void write_text(int row, int column, const char *text, unsigned char color);

#endif
