#include "platform/text_raster.h"
#include "platform/text_styles.h"
#include "platform/cp932_table.h"
#include "platform/stb/stb_image.h"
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
    uint8_t packed_face;
    bool bold;
    FT_Render_Mode mode;
    std::unordered_map<uint16_t,Glyph> glyphs;
};
Font fonts[12];
bool meiryo;
uint32_t settings[4]; // FontSmoothing, Type, Contrast, Orientation from the source machine.
double linear_color[256];

// Th18GdiFonts.cs records cell-relative ink bounds and an independent DEFLATE stream per glyph.
struct PackedGlyph {
    uint32_t offset;
    uint16_t bytes;
    int16_t advance, left, top;
    uint16_t width, height;
};
std::FILE* gdi_file;
std::vector<uint16_t> gdi_codes;
std::vector<PackedGlyph> gdi_entries;
std::vector<uint8_t> gdi_blend;

void load_gdi_index() {
    uint32_t index;
    std::fread(&index, sizeof(index), 1, gdi_file);
    std::fseek(gdi_file, index, SEEK_SET);
    meiryo = std::fgetc(gdi_file) != 0;
    const int face_count = std::fgetc(gdi_file);
    for (auto& font : fonts) font.packed_face = uint8_t(std::fgetc(gdi_file));
    uint16_t codes, classes;
    std::fread(&codes, sizeof(codes), 1, gdi_file);
    std::fread(&classes, sizeof(classes), 1, gdi_file);
    gdi_codes.resize(codes);
    gdi_entries.resize(size_t(face_count) * codes);
    gdi_blend.resize(size_t(classes) * 16 * 256);
    std::fread(gdi_codes.data(), sizeof(uint16_t), codes, gdi_file);
    std::fread(gdi_entries.data(), sizeof(PackedGlyph), gdi_entries.size(), gdi_file);
    std::fread(gdi_blend.data(), 1, gdi_blend.size(), gdi_file);
}

Glyph load_gdi_glyph(const Font& font, uint16_t code) {
    const auto pos = std::lower_bound(gdi_codes.begin(), gdi_codes.end(), code) - gdi_codes.begin();
    const auto& e = gdi_entries[font.packed_face * gdi_codes.size() + pos];
    Glyph result{e.left, e.top, e.width, e.height, e.advance};
    if (e.bytes) {
        std::vector<char> compressed(e.bytes);
        std::fseek(gdi_file, e.offset, SEEK_SET);
        std::fread(compressed.data(), 1, compressed.size(), gdi_file);
        result.rgb.resize(size_t(e.width) * e.height * 3);
        stbi_zlib_decode_noheader_buffer(reinterpret_cast<char*>(result.rgb.data()), int(result.rgb.size()),
                                         compressed.data(), int(compressed.size()));
    }
    return result;
}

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
    if(gdi_file)return font.glyphs.emplace(code,load_gdi_glyph(font,code)).first->second;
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
    Glyph result{slot->bitmap_left,font.ascent-slot->bitmap_top,int(bitmap.width)/(lcd?3:1),int(bitmap.rows),advance};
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
    gdi_file = file_open("fonts/th18-gdi.bin", "rb");
    if (gdi_file) {
        load_gdi_index();
        return;
    }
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
    for(int i=0;i<12;++i) {
        const auto& style = kTextFontStyles[i];
        const bool serif = style.mincho;
        const bool use_meiryo=meiryo&&!serif;
        auto& font=fonts[i];font.glyphs.clear();
        font.face=use_meiryo?faces[2]:serif&&faces[1]?faces[1]:faces[0];
        const auto* os2=static_cast<const TT_OS2*>(FT_Get_Sfnt_Table(font.face,ft_sfnt_os2));
        const int height=meiryo ? style.meiryo_height : style.height;
        font.y_ppem=int(FT_MulDiv(height,font.face->units_per_EM,os2->usWinAscent+os2->usWinDescent));
        const int average=int(FT_MulDiv(os2->xAvgCharWidth,font.y_ppem,font.face->units_per_EM));
        font.x_ppem=int(FT_MulDiv(average,font.face->units_per_EM,os2->xAvgCharWidth));
        font.ascent=int(FT_MulDiv(os2->usWinAscent,font.y_ppem,font.face->units_per_EM));
        font.bold=(meiryo ? style.meiryo_weight : style.weight)>=600;
        const bool smooth=settings[0] && (FT_Get_Gasp(font.face,font.y_ppem)&FT_GASP_DO_GRAY);
        font.mode=!smooth?FT_RENDER_MODE_MONO:settings[1]==2?FT_RENDER_MODE_LCD:FT_RENDER_MODE_NORMAL;
        storage_log("font %d: %s %dx%d ascent=%d bold=%d mode=%d",i,font.face->family_name,
            font.x_ppem,font.y_ppem,font.ascent,font.bold,int(font.mode));
    }
}
void text_raster_shutdown() {
    for(auto& font:fonts)font.glyphs.clear();
    if (gdi_file) {
        std::fclose(gdi_file);
        gdi_file = nullptr;
        gdi_codes.clear(); gdi_entries.clear(); gdi_blend.clear();
        return;
    }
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
        const int left=x+character.left,top=y+character.top;
        for(int yy=std::max(0,top);yy<std::min(raster->height,top+character.height);++yy)
        for(int xx=std::max(0,left);xx<std::min(raster->width,left+character.width);++xx) {
            const uint8_t* alpha=character.rgb.data()+((yy-top)*character.width+xx-left)*3;
            if(!(alpha[0]|alpha[1]|alpha[2]))continue;
            uint16_t& target=raster->pixels[size_t(yy)*raster->width+xx];
            uint16_t pixel=0;
            for(int component=0;component<3;++component) {
                const int shift=(2-component)*4;
                const int bg = (target>>shift)&15;
                if (gdi_file) {
                    pixel |= uint16_t(gdi_blend[(size_t(alpha[component])*16+bg)*256+foreground[component]]) << shift;
                    continue;
                }
                const int background=bg*17;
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
