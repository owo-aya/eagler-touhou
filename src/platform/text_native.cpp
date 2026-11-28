#include "platform/text_raster.h"
#include <windows.h>
#include <cwchar>
#include <vector>

namespace {
HFONT fonts[12];
bool meiryo;
int CALLBACK found_font(const LOGFONTW*,const TEXTMETRICW*,DWORD,LPARAM) {
    meiryo=true;return 0;
}
}

struct TextRaster {
    HDC dc;
    HBITMAP bitmap;
    HGDIOBJ old_bitmap,old_font;
    uint16_t* pixels;
};

void text_raster_init() {
    // 4704c0: Meiryo's presence changes both the font and the source crop.
    constexpr const wchar_t* meiryo_name=L"\u30e1\u30a4\u30ea\u30aa";
    constexpr const wchar_t* gothic=L"\uff2d\uff33 \u30b4\u30b7\u30c3\u30af";
    constexpr const wchar_t* mincho=L"\uff2d\uff33 \u660e\u671d";
    LOGFONTW query{};std::wcscpy(query.lfFaceName,meiryo_name);query.lfCharSet=DEFAULT_CHARSET;
    HDC dc=GetDC(nullptr);meiryo=false;
    EnumFontFamiliesExW(dc,&query,found_font,0,0);ReleaseDC(nullptr,dc);
    const int heights[]={32,32,15,15,40,40,15,15,28,24,64,64};
    const int meiryo_heights[]={48,32,16,15,60,40,16,15,42,36,96,64};
    for(int i=0;i<12;++i) {
        const bool serif=i==1||i==3||i==5||i==7||i==11;
        const bool small=i==2||i==3||i==6||i==7;
        const bool use_meiryo=meiryo&&!serif;
        fonts[i]=CreateFontW(use_meiryo?meiryo_heights[i]:heights[i],0,0,0,
            serif?(small?700:600):(small&&!meiryo?700:400),0,0,0,SHIFTJIS_CHARSET,0,0,2,
            use_meiryo?1:0x11,use_meiryo?meiryo_name:serif?mincho:gothic);
    }
}
void text_raster_shutdown() {for(HFONT font:fonts)DeleteObject(font);}
bool text_raster_meiryo() {return meiryo;}
TextRaster* text_raster_begin(int font,int width,int height) {
    auto* raster=new TextRaster{};
    BITMAPV4HEADER bitmap{};
    bitmap.bV4Size=sizeof(bitmap);bitmap.bV4Width=width;bitmap.bV4Height=-height;
    bitmap.bV4Planes=1;bitmap.bV4BitCount=16;bitmap.bV4V4Compression=BI_BITFIELDS;
    bitmap.bV4RedMask=0x0f00;bitmap.bV4GreenMask=0x00f0;bitmap.bV4BlueMask=0x000f;bitmap.bV4AlphaMask=0xf000;
    raster->dc=CreateCompatibleDC(nullptr);
    raster->bitmap=CreateDIBSection(raster->dc,reinterpret_cast<BITMAPINFO*>(&bitmap),DIB_RGB_COLORS,
        reinterpret_cast<void**>(&raster->pixels),nullptr,0);
    raster->old_bitmap=SelectObject(raster->dc,raster->bitmap);
    raster->old_font=SelectObject(raster->dc,fonts[font]);
    SetBkMode(raster->dc,TRANSPARENT);
    return raster;
}
uint16_t* text_raster_pixels(TextRaster* raster) {GdiFlush();return raster->pixels;}
void text_raster_draw(TextRaster* raster,int x,int y,uint32_t color,const char* sjis,int bytes) {
    std::vector<wchar_t> wide(bytes);
    const int length=MultiByteToWideChar(932,0,sjis,bytes,wide.data(),bytes);
    SetTextColor(raster->dc,color);TextOutW(raster->dc,x,y,wide.data(),length);
}
void text_raster_end(TextRaster* raster) {
    SelectObject(raster->dc,raster->old_font);SelectObject(raster->dc,raster->old_bitmap);
    DeleteObject(raster->bitmap);DeleteDC(raster->dc);delete raster;
}
