#include "platform/text_raster.h"
#include "platform/cp932_table.h"
#include "resources/dat.h"
#include "storage/storage.h"
#include <ft2build.h>
#include FT_FREETYPE_H
#include FT_TRUETYPE_TABLES_H
#include FT_DRIVER_H
#include FT_MODULE_H
#include FT_LCD_FILTER_H
#include FT_GASP_H
#include FT_OUTLINE_H
#include FT_BITMAP_H
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <unordered_map>
#include <vector>

namespace {
FT_Library library;
FT_Face faces[3]{}; // Gothic, Mincho, Meiryo.
struct Glyph {
    int left,top,width,height,advance;
    std::vector<uint8_t> rgb;
};
struct Font {
    FT_Face face;
    int x_ppem,y_ppem,ascent;
    bool bold;
    FT_Render_Mode mode;
    std::unordered_map<uint16_t,Glyph> glyphs;
};
Font fonts[12];
bool meiryo;
uint32_t settings[4]; // FontSmoothing, Type, Contrast, Orientation from the source machine.
double linear_color[256];

void load_font(FT_Face& face,const char* path) {
    FT_New_Face(library, path, 0, &face);
    FT_Select_Charmap(face, FT_ENCODING_UNICODE);
}
uint16_t next_character(const uint8_t*& text,const uint8_t* end) {
    const uint8_t first=*text++;
    if(((first>=0x81&&first<=0x9f)||(first>=0xe0&&first<=0xfc)) && text<end) {
        const int page=first<0xa0?first-0x81:first-0xc1;
        if(const uint16_t code=kCp932Double[page*256+*text]) {++text;return code;}
    }
    return first==0?0:kCp932Single[first]?kCp932Single[first]:0xfffd;
}

const Glyph& glyph(Font& font,uint16_t code) {
    const auto existing=font.glyphs.find(code);
    if(existing!=font.glyphs.end())return existing->second;
    FT_Set_Pixel_Sizes(font.face,font.x_ppem,font.y_ppem);
    const FT_Int32 flags=font.mode==FT_RENDER_MODE_MONO?FT_LOAD_TARGET_MONO:
        FT_LOAD_NO_BITMAP|(font.mode==FT_RENDER_MODE_LCD?FT_LOAD_TARGET_LCD:FT_LOAD_TARGET_NORMAL);
    FT_Load_Char(font.face,code,flags);
    FT_GlyphSlot slot=font.face->glyph;
    const int advance=int((slot->advance.x+32)/64)+(font.bold?1:0);
    // GDI lays out a 15px MS Gothic glyph on the rounded 16px horizontal grid,
    // but takes the ink from its 15x15 embedded strike.
    if (font.mode == FT_RENDER_MODE_MONO && font.x_ppem != font.y_ppem && FT_HAS_FIXED_SIZES(font.face)) {
        FT_Set_Pixel_Sizes(font.face, font.y_ppem, font.y_ppem);
        if (FT_Load_Char(font.face, code, FT_LOAD_SBITS_ONLY | FT_LOAD_TARGET_MONO)) {
            FT_Set_Pixel_Sizes(font.face, font.x_ppem, font.y_ppem);
            FT_Load_Char(font.face, code, flags);
        }
    }
    // GDI's synthetic bold on these faces grows the cell horizontally by one
    // pixel; the measured ascent, descent and glyph origin stay unchanged.
    if(font.bold) {
        if(slot->format==FT_GLYPH_FORMAT_OUTLINE)FT_Outline_EmboldenXY(&slot->outline,64,0);
        else {
            FT_GlyphSlot_Own_Bitmap(slot);
            FT_Bitmap_Embolden(library,&slot->bitmap,64,0);
        }
    }
    FT_Render_Glyph(slot,font.mode);
    const auto& bitmap=slot->bitmap;
    const bool lcd=bitmap.pixel_mode==FT_PIXEL_MODE_LCD;
    Glyph result{slot->bitmap_left,slot->bitmap_top,int(bitmap.width)/(lcd?3:1),int(bitmap.rows),advance};
    result.rgb.resize(size_t(result.width)*result.height*3);
    for(int y=0;y<result.height;++y) {
        const uint8_t* row=bitmap.buffer+y*bitmap.pitch;
        for(int x=0;x<result.width;++x)for(int component=0;component<3;++component) {
            uint8_t coverage;
            if(bitmap.pixel_mode==FT_PIXEL_MODE_MONO)coverage=(row[x/8]&(0x80>>(x&7)))?255:0;
            else if(lcd)coverage=row[x*3+(settings[3]==1?component:2-component)];
            else coverage=row[x];
            result.rgb[(size_t(y)*result.width+x)*3+component]=coverage;
        }
    }
    return font.glyphs.emplace(code,std::move(result)).first->second;
}
}

struct TextRaster {Font* font;int width,height;std::vector<uint16_t> pixels;};

void text_raster_init() {
    FT_Init_FreeType(&library);
    load_font(faces[0], "fonts/msgothic.ttc");
    if (file_exists("fonts/msmincho.ttc")) load_font(faces[1], "fonts/msmincho.ttc");
    meiryo = file_exists("fonts/meiryo.ttc");
    if (meiryo) load_font(faces[2], "fonts/meiryo.ttc");
    size_t bytes;
    void* data = file_read("fonts/gdi-settings.dat", &bytes, true);
    std::memcpy(settings,data,sizeof(settings));std::free(data);
    FT_UInt interpreter = settings[0] && settings[1] == 2 ? TT_INTERPRETER_VERSION_40 : TT_INTERPRETER_VERSION_35;
    FT_Property_Set(library, "truetype", "interpreter-version", &interpreter);
    FT_Library_SetLcdFilter(library, FT_LCD_FILTER_DEFAULT);
    for(int i=0;i<256;++i)linear_color[i]=std::pow(i/255.0,settings[2]/1000.0);
    const int heights[]={32,32,15,15,40,40,15,15,28,24,64,64};
    const int meiryo_heights[]={48,32,16,15,60,40,16,15,42,36,96,64};
    for(int i=0;i<12;++i) {
        const bool serif=i==1||i==3||i==5||i==7||i==11;
        const bool small=i==2||i==3||i==6||i==7;
        const bool use_meiryo=meiryo&&!serif;
        auto& font=fonts[i];font.glyphs.clear();
        font.face=use_meiryo?faces[2]:serif&&faces[1]?faces[1]:faces[0];
        const auto* os2=static_cast<const TT_OS2*>(FT_Get_Sfnt_Table(font.face,ft_sfnt_os2));
        const int height=use_meiryo?meiryo_heights[i]:heights[i];
        font.y_ppem=int(FT_MulDiv(height,font.face->units_per_EM,os2->usWinAscent+os2->usWinDescent));
        const int average=int(FT_MulDiv(os2->xAvgCharWidth,font.y_ppem,font.face->units_per_EM));
        font.x_ppem=int(FT_MulDiv(average,font.face->units_per_EM,os2->xAvgCharWidth));
        font.ascent=int(FT_MulDiv(os2->usWinAscent,font.y_ppem,font.face->units_per_EM));
        font.bold=serif||(small&&!meiryo);
        const bool smooth=settings[0] && (FT_Get_Gasp(font.face,font.y_ppem)&FT_GASP_DO_GRAY);
        font.mode=!smooth?FT_RENDER_MODE_MONO:settings[1]==2?FT_RENDER_MODE_LCD:FT_RENDER_MODE_NORMAL;
        storage_log("font %d: %s %dx%d ascent=%d bold=%d mode=%d",i,font.face->family_name,
            font.x_ppem,font.y_ppem,font.ascent,font.bold,int(font.mode));
    }
}
void text_raster_shutdown() {
    for(auto& font:fonts)font.glyphs.clear();
    for (FT_Face& face : faces) if (face) {
        FT_Done_Face(face);
        face = nullptr;
    }
    FT_Done_FreeType(library);
}
bool text_raster_meiryo() {return meiryo;}
TextRaster* text_raster_begin(int font,int width,int height) {
    return new TextRaster{&fonts[font],width,height,std::vector<uint16_t>(size_t(width)*height)};
}
uint16_t* text_raster_pixels(TextRaster* raster) {return raster->pixels.data();}
void text_raster_draw(TextRaster* raster,int x,int y,uint32_t color,const char* sjis,int bytes) {
    const uint8_t* text=reinterpret_cast<const uint8_t*>(sjis);const uint8_t* end=text+bytes;
    const int foreground[]={int(color&255),int(color>>8&255),int(color>>16&255)}; // COLORREF.
    while(text<end) {
        const uint16_t code=next_character(text,end);
        const auto& character=glyph(*raster->font,code);
        const int left=x+character.left,top=y+raster->font->ascent-character.top;
        for(int yy=std::max(0,top);yy<std::min(raster->height,top+character.height);++yy)
        for(int xx=std::max(0,left);xx<std::min(raster->width,left+character.width);++xx) {
            const uint8_t* alpha=character.rgb.data()+((yy-top)*character.width+xx-left)*3;
            if(!(alpha[0]|alpha[1]|alpha[2]))continue;
            uint16_t& target=raster->pixels[size_t(yy)*raster->width+xx];
            uint16_t pixel=0;
            for(int component=0;component<3;++component) {
                const int shift=(2-component)*4;
                const int background=((target>>shift)&15)*17;
                const double opacity=alpha[component]/255.0;
                const double value=linear_color[foreground[component]]*opacity+linear_color[background]*(1-opacity);
                const int mixed=int(std::pow(value,1000.0/settings[2])*255.0+0.5);
                pixel|=uint16_t((mixed>>4)<<shift);
            }
            target=pixel; // GDI's writes clear the unused alpha bits of this 16-bit DIB.
        }
        x+=character.advance;
    }
}
void text_raster_end(TextRaster* raster) {delete raster;}
