/* The clip-on screen's own drawing code, for the browser. page.html puts a view_t here and gets the picture back. */
#include "../screen/view.h"
#include "../screen/draw.h"

static view_t view;

__attribute__((export_name("view_at"))) view_t *view_at(void)
{
  return &view;
}

__attribute__((export_name("frame_at"))) uint8_t *frame_at(void)
{
  return screen_frame[0];
}

__attribute__((export_name("draw"))) void draw(void)
{
  view_draw(&view);
}

void *memset(void *to, int v, unsigned long n)
{
  for (volatile uint8_t *p = to; n--; ) {
    *p++ = (uint8_t)v;
  }
  return to;
}
