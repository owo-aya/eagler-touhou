#pragma once
#include <cstdint>

struct TextRaster;
void text_raster_init();
void text_raster_shutdown();
bool text_raster_meiryo();
TextRaster* text_raster_begin(int font,int width,int height);
uint16_t* text_raster_pixels(TextRaster* raster);
void text_raster_draw(TextRaster* raster,int x,int y,uint32_t color,const char* sjis,int bytes);
void text_raster_end(TextRaster* raster);
