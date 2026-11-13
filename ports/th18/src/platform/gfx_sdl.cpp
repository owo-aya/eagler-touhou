#include "platform/gfx.h"
#include "platform/win32_app.h"
#include "platform/texture_pixels.h"
#include "presentation/anm.h"
#include "resources/anm_file.h"
#include "stage/background.h"
#include "storage/storage.h"
#include "dev/compare.h"
#include "core/app.h"
#include "core/x87.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_opengl.h>
#include <SDL3/SDL_opengl_glext.h>
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#include "platform/stb/stb_image.h"

namespace {
// Windows exports OpenGL 1.1; SDL resolves the functions used by this renderer.
#define GL_FUNCTIONS(X) \
 X(PFNGLGENBUFFERSPROC,GenBuffers) X(PFNGLDELETEBUFFERSPROC,DeleteBuffers) \
 X(PFNGLBINDBUFFERPROC,BindBuffer) X(PFNGLBUFFERDATAPROC,BufferData) \
 X(PFNGLGENVERTEXARRAYSPROC,GenVertexArrays) X(PFNGLDELETEVERTEXARRAYSPROC,DeleteVertexArrays) \
 X(PFNGLBINDVERTEXARRAYPROC,BindVertexArray) X(PFNGLVERTEXATTRIBPOINTERPROC,VertexAttribPointer) \
 X(PFNGLENABLEVERTEXATTRIBARRAYPROC,EnableVertexAttribArray) X(PFNGLDISABLEVERTEXATTRIBARRAYPROC,DisableVertexAttribArray) \
 X(PFNGLVERTEXATTRIB4FPROC,VertexAttrib4f) X(PFNGLCREATESHADERPROC,CreateShader) \
 X(PFNGLSHADERSOURCEPROC,ShaderSource) X(PFNGLCOMPILESHADERPROC,CompileShader) \
 X(PFNGLGETSHADERINFOLOGPROC,GetShaderInfoLog) X(PFNGLDELETESHADERPROC,DeleteShader) \
 X(PFNGLCREATEPROGRAMPROC,CreateProgram) X(PFNGLATTACHSHADERPROC,AttachShader) \
 X(PFNGLLINKPROGRAMPROC,LinkProgram) X(PFNGLGETPROGRAMINFOLOGPROC,GetProgramInfoLog) \
 X(PFNGLUSEPROGRAMPROC,UseProgram) X(PFNGLDELETEPROGRAMPROC,DeleteProgram) \
 X(PFNGLGETUNIFORMLOCATIONPROC,GetUniformLocation) X(PFNGLUNIFORM1IPROC,Uniform1i) \
 X(PFNGLUNIFORM1FPROC,Uniform1f) X(PFNGLUNIFORM4FPROC,Uniform4f) \
 X(PFNGLUNIFORMMATRIX4FVPROC,UniformMatrix4fv) X(PFNGLGENFRAMEBUFFERSPROC,GenFramebuffers) \
 X(PFNGLDELETEFRAMEBUFFERSPROC,DeleteFramebuffers) X(PFNGLBINDFRAMEBUFFERPROC,BindFramebuffer) \
 X(PFNGLFRAMEBUFFERTEXTURE2DPROC,FramebufferTexture2D) X(PFNGLBLITFRAMEBUFFERPROC,BlitFramebuffer) \
 X(PFNGLGENRENDERBUFFERSPROC,GenRenderbuffers) X(PFNGLDELETERENDERBUFFERSPROC,DeleteRenderbuffers) \
 X(PFNGLBINDRENDERBUFFERPROC,BindRenderbuffer) X(PFNGLRENDERBUFFERSTORAGEPROC,RenderbufferStorage) \
 X(PFNGLFRAMEBUFFERRENDERBUFFERPROC,FramebufferRenderbuffer) \
 X(PFNGLBLENDFUNCSEPARATEPROC,BlendFuncSeparate) X(PFNGLBLENDEQUATIONSEPARATEPROC,BlendEquationSeparate)
#define DECLARE_GL(type,name) type p##name;
GL_FUNCTIONS(DECLARE_GL)
#undef DECLARE_GL

struct Texture {
    GLuint id=0,framebuffer=0;
    int width,height;
    D3DFORMAT format;
    int references=1;
};
struct Depth {GLuint id;int references=1;};
SDL_GLContext context;
HWND window_handle;
HMODULE d3dx_math;
Texture *scene,*sample,*bound_texture;
Depth* depth_surface;
GLuint program,vertices,vertex_array;
float render_scale=1;
bool reset_pending,interval_one;
D3DCOLOR clear_color=0xff000000;
DWORD render_state[256],texture_stage[33],sampler[14],vertex_format;
D3DMATRIX transforms[257];
D3DVIEWPORT9 viewport;
RECT scissor;
enum Uniform {
    World,View,Projection,TextureMatrix,Viewport,Transformed,TextureTransform,
    FogEnabled,FogRange,FogStart,FogEnd,FogColor,HasTexture,Factor,
    ColorOp,ColorArg1,ColorArg2,AlphaOp,AlphaArg1,AlphaArg2,AlphaTest,AlphaRef,UniformCount
};
GLint uniforms[UniformCount];

constexpr const char* vertex_source=R"GLSL(#version 330 core
layout(location=0) in vec4 position;
layout(location=1) in vec4 color;
layout(location=2) in vec2 texcoord;
uniform mat4 world,view,projection,textureMatrix;
uniform vec4 viewport;
uniform bool transformed,textureTransform,fogEnabled,fogRange;
uniform float fogStart,fogEnd;
out vec4 vertexColor;
out vec2 textureUV;
out float vertexFog;
void main() {
    vec4 eye=view*world*vec4(position.xyz,1.0);
    if(transformed) {
        vec2 point=(position.xy-viewport.xy+0.5)/viewport.zw;
        gl_Position=vec4(point*2.0-1.0,position.z*2.0-1.0,1.0)/position.w;
    } else {
        gl_Position=projection*eye;
        gl_Position.y=-gl_Position.y;
        gl_Position.xy+=gl_Position.w/viewport.zw;
        gl_Position.z=2.0*gl_Position.z-gl_Position.w;
    }
    vertexColor=color.bgra;
    textureUV=textureTransform&&!transformed?(textureMatrix*vec4(texcoord,1.0,0.0)).xy:texcoord;
    float distance=fogRange?length(eye.xyz):abs(eye.z);
    vertexFog=fogEnabled&&!transformed?clamp((fogEnd-distance)/(fogEnd-fogStart),0.0,1.0):1.0;
})GLSL";
constexpr const char* fragment_source=R"GLSL(#version 330 core
in vec4 vertexColor;
in vec2 textureUV;
in float vertexFog;
uniform sampler2D image;
uniform bool hasTexture,alphaTest,fogEnabled;
uniform float alphaRef;
uniform vec4 factor,fogColor;
uniform int colorOp,colorArg1,colorArg2,alphaOp,alphaArg1,alphaArg2;
out vec4 pixel;
vec4 argument(int kind,vec4 texel) {
    return kind==2?texel:kind==3?factor:vertexColor;
}
vec4 combine(int operation,vec4 first,vec4 second) {
    return operation==2?first:operation==3?second:first*second;
}
void main() {
    vec4 texel=hasTexture?texture(image,textureUV):vec4(1.0);
    pixel=combine(colorOp,argument(colorArg1,texel),argument(colorArg2,texel));
    pixel.a=combine(alphaOp,argument(alphaArg1,texel),argument(alphaArg2,texel)).a;
    if(alphaTest&&pixel.a*255.0<alphaRef)discard;
    if(fogEnabled)pixel.rgb=mix(fogColor.rgb,pixel.rgb,vertexFog);
})GLSL";

GLuint compile_shader(GLenum kind,const char* source) {
    GLuint shader=pCreateShader(kind);
    pShaderSource(shader,1,&source,nullptr);pCompileShader(shader);
    char message[2048];GLsizei length;
    pGetShaderInfoLog(shader,sizeof(message),&length,message);
    if(length)storage_log("OpenGL shader: %s",message);
    return shader;
}

Texture* create_texture(int width,int height,D3DFORMAT format,const uint32_t* pixels=nullptr) {
    auto* texture=new Texture{0,0,width,height,format};
    glGenTextures(1,&texture->id);glBindTexture(GL_TEXTURE_2D,texture->id);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
    const GLint internal_format=format==D3DFMT_A4R4G4B4?GL_RGBA4:
        format==D3DFMT_R5G6B5?GL_RGB565:GL_RGBA8;
    glTexImage2D(GL_TEXTURE_2D,0,internal_format,width,height,0,GL_BGRA,GL_UNSIGNED_BYTE,pixels);
    return texture;
}

GLuint framebuffer(Texture* texture) {
    if(!texture->framebuffer) {
        pGenFramebuffers(1,&texture->framebuffer);
        pBindFramebuffer(GL_FRAMEBUFFER,texture->framebuffer);
        pFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture->id,0);
    }
    return texture->framebuffer;
}

void bind_scene() {
    pBindFramebuffer(GL_FRAMEBUFFER,framebuffer(scene));
    pFramebufferRenderbuffer(GL_FRAMEBUFFER,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,depth_surface?depth_surface->id:0);
}

void reset_state() {
    std::memset(render_state,0,sizeof(render_state));
    std::memset(texture_stage,0,sizeof(texture_stage));
    std::memset(sampler,0,sizeof(sampler));
    render_state[D3DRS_ZENABLE]=TRUE;render_state[D3DRS_ZWRITEENABLE]=TRUE;
    render_state[D3DRS_ZFUNC]=D3DCMP_LESSEQUAL;render_state[D3DRS_TEXTUREFACTOR]=0xffffffff;
    texture_stage[D3DTSS_COLOROP]=D3DTOP_MODULATE;
    texture_stage[D3DTSS_ALPHAOP]=D3DTOP_SELECTARG1;
    texture_stage[D3DTSS_COLORARG1]=texture_stage[D3DTSS_ALPHAARG1]=D3DTA_TEXTURE;
    texture_stage[D3DTSS_COLORARG2]=texture_stage[D3DTSS_ALPHAARG2]=D3DTA_CURRENT;
    for(auto& matrix:transforms) {
        matrix={};matrix._11=matrix._22=matrix._33=matrix._44=1;
    }
    gfx_initialize_anm_state();
}

void create_scene() {
    render_scale=platform_display_scale();
    scene=create_texture(int(640*render_scale),int(480*render_scale),D3DFMT_A8R8G8B8);
    sample=create_texture(scene->width,scene->height,D3DFMT_A8R8G8B8);
    framebuffer(sample);bind_scene();
    viewport={0,0,DWORD(scene->width),DWORD(scene->height),0,1};
    gfx_create_camera_state();
}

void release_scene() {
    gfx_set_texture(nullptr);
    gfx_set_depth_surface(nullptr);
    gfx_release_camera_state();
    gfx_release_texture(scene);gfx_release_texture(sample);
}

void enable(GLenum state,bool value) {if(value)glEnable(state);else glDisable(state);}
float as_float(DWORD value) {float result;std::memcpy(&result,&value,4);return result;}
void color_uniform(Uniform field,DWORD color) {
    pUniform4f(uniforms[field],float(color>>16&255)/255,float(color>>8&255)/255,
               float(color&255)/255,float(color>>24)/255);
}
GLenum blend_factor(DWORD value) {
    const GLenum factors[]={0,GL_ZERO,GL_ONE,GL_SRC_COLOR,GL_ONE_MINUS_SRC_COLOR,
        GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_DST_ALPHA,GL_ONE_MINUS_DST_ALPHA,
        GL_DST_COLOR,GL_ONE_MINUS_DST_COLOR,GL_SRC_ALPHA_SATURATE};
    return factors[value];
}
GLenum blend_operation(DWORD value) {
    const GLenum operations[]={0,GL_FUNC_ADD,GL_FUNC_SUBTRACT,GL_FUNC_REVERSE_SUBTRACT,GL_MIN,GL_MAX};
    return operations[value];
}
GLenum texture_address(DWORD value) {
    const GLenum modes[]={0,GL_REPEAT,GL_MIRRORED_REPEAT,GL_CLAMP_TO_EDGE};
    return modes[value];
}
}

bool gfx_init(HWND hwnd) {
    window_handle=hwnd;
    context=SDL_GL_CreateContext(platform_sdl_window());
    if(!context){storage_log("OpenGL context: %s",SDL_GetError());return false;}
#define LOAD_GL(type,name) p##name=reinterpret_cast<type>(SDL_GL_GetProcAddress("gl" #name));
    GL_FUNCTIONS(LOAD_GL)
#undef LOAD_GL
    storage_log("OpenGL: %s / %s",glGetString(GL_VERSION),glGetString(GL_RENDERER));
    program=pCreateProgram();
    GLuint vertex=compile_shader(GL_VERTEX_SHADER,vertex_source),fragment=compile_shader(GL_FRAGMENT_SHADER,fragment_source);
    pAttachShader(program,vertex);pAttachShader(program,fragment);pLinkProgram(program);
    pDeleteShader(vertex);pDeleteShader(fragment);
    char message[2048];GLsizei length;pGetProgramInfoLog(program,sizeof(message),&length,message);
    if(length)storage_log("OpenGL program: %s",message);
    const char* names[]={"world","view","projection","textureMatrix","viewport","transformed","textureTransform",
        "fogEnabled","fogRange","fogStart","fogEnd","fogColor","hasTexture","factor",
        "colorOp","colorArg1","colorArg2","alphaOp","alphaArg1","alphaArg2","alphaTest","alphaRef"};
    for(int i=0;i<UniformCount;++i)uniforms[i]=pGetUniformLocation(program,names[i]);
    pGenBuffers(1,&vertices);pGenVertexArrays(1,&vertex_array);
    glDisable(GL_DITHER);glPixelStorei(GL_UNPACK_ALIGNMENT,1);glPixelStorei(GL_PACK_ALIGNMENT,1);
    // CPU D3DX matrix routines remain until their original rounding is ported.
    d3dx_math=LoadLibraryA("d3dx9_43.dll");
    x87_set_control(0x007f); // Original D3D CreateDevice changes the main thread's x87 control.
    create_scene();reset_state();
    return true;
}

void gfx_set_display_mode(bool,int,int) {
    const auto* desktop=SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(platform_sdl_window()));
    interval_one=!compare_enabled()&&storage_config().data[0x4d]!=3&&desktop->refresh_rate==60.0f;
    SDL_GL_SetSwapInterval(interval_one?1:0);
    reset_pending=true;
}
bool gfx_ready() {
    if(!reset_pending)return true;
    stage_background_release_depth();release_scene();create_scene();stage_background_create_depth();reset_state();
    reset_pending=false;app_context()->runtime_flags|=0x10u;
    return true;
}
void gfx_shutdown() {
    release_scene();pDeleteBuffers(1,&vertices);pDeleteVertexArrays(1,&vertex_array);pDeleteProgram(program);
    FreeLibrary(d3dx_math);SDL_GL_DestroyContext(context);
}
bool gfx_begin() {
    if(reset_pending)return false;
    bind_scene();gfx_begin_anm_frame();return true;
}
void gfx_clear() {
    anm_flush_batch();bind_scene();
    viewport={0,0,DWORD(scene->width),DWORD(scene->height),0,1};
    render_state[D3DRS_SCISSORTESTENABLE]=FALSE;
    gfx_clear_surface(D3DCLEAR_TARGET,clear_color,1);
    gfx_select_camera(2);
}
void gfx_end() {
    anm_end_batch();pBindFramebuffer(GL_DRAW_FRAMEBUFFER,0);
    glDisable(GL_SCISSOR_TEST);glClearColor(0,0,0,1);glClear(GL_COLOR_BUFFER_BIT);
    int width,height;SDL_GetWindowSizeInPixels(platform_sdl_window(),&width,&height);
    int draw_width=width,draw_height=height;
    if(width*3>height*4)draw_width=height*4/3;else draw_height=width*3/4;
    const int x=(width-draw_width)/2,y=(height-draw_height)/2;
    pBindFramebuffer(GL_READ_FRAMEBUFFER,framebuffer(scene));
    // Scene row zero represents the top, matching ANM uploads and copy RECTs.
    pBlitFramebuffer(0,0,scene->width,scene->height,x,y+draw_height,x+draw_width,y,GL_COLOR_BUFFER_BIT,GL_NEAREST);
    viewport={0,0,DWORD(width),DWORD(height),0,1};render_state[D3DRS_SCISSORTESTENABLE]=FALSE;
}
void gfx_present() {SDL_GL_SwapWindow(platform_sdl_window());}
bool gfx_raster_wait() {return false;}
bool gfx_present_interval_one() {return interval_one;}
void gfx_wait_vblank() {} // SDL swap interval owns the portable presentation wait.
float gfx_render_scale() {return render_scale;}
HWND gfx_hwnd() {return window_handle;}
void gfx_set_clear_color(D3DCOLOR color) {clear_color=color;}

void gfx_set_render_state(D3DRENDERSTATETYPE state,DWORD value) {render_state[state]=value;}
void gfx_get_render_state(D3DRENDERSTATETYPE state,DWORD* value) {*value=render_state[state];}
void gfx_set_texture_stage(D3DTEXTURESTAGESTATETYPE state,DWORD value) {texture_stage[state]=value;}
void gfx_set_sampler_state(D3DSAMPLERSTATETYPE state,DWORD value) {sampler[state]=value;}
void gfx_get_sampler_state(D3DSAMPLERSTATETYPE state,DWORD* value) {*value=sampler[state];}
void gfx_set_transform(D3DTRANSFORMSTATETYPE state,const D3DMATRIX* value) {transforms[state]=*value;}
void gfx_get_transform(D3DTRANSFORMSTATETYPE state,D3DMATRIX* value) {*value=transforms[state];}
void gfx_set_viewport(const D3DVIEWPORT9* value) {viewport=*value;}
void gfx_get_viewport(D3DVIEWPORT9* value) {*value=viewport;}
void gfx_set_scissor(const RECT* value) {scissor=*value;}
void gfx_set_vertex_format(DWORD value) {vertex_format=value;}
void gfx_set_texture(const void* handle) {
    auto* texture=static_cast<Texture*>(const_cast<void*>(handle));
    if(texture)++texture->references;
    if(bound_texture)gfx_release_texture(bound_texture);
    bound_texture=texture;
}
void gfx_release_texture(void* handle) {
    auto* texture=static_cast<Texture*>(handle);
    if(--texture->references)return;
    if(texture->framebuffer)pDeleteFramebuffers(1,&texture->framebuffer);
    glDeleteTextures(1,&texture->id);delete texture;
}
void* gfx_create_depth_surface(UINT width,UINT height) {
    auto* depth=new Depth;
    pGenRenderbuffers(1,&depth->id);pBindRenderbuffer(GL_RENDERBUFFER,depth->id);
    pRenderbufferStorage(GL_RENDERBUFFER,GL_DEPTH_COMPONENT16,width,height);
    return depth;
}
void* gfx_get_depth_surface() {if(depth_surface)++depth_surface->references;return depth_surface;}
void gfx_set_depth_surface(void* handle) {
    auto* depth=static_cast<Depth*>(handle);
    if(depth)++depth->references;
    if(depth_surface)gfx_release_depth_surface(depth_surface);
    depth_surface=depth;
}
void gfx_release_depth_surface(void* handle) {
    auto* depth=static_cast<Depth*>(handle);
    if(--depth->references)return;
    pDeleteRenderbuffers(1,&depth->id);delete depth;
}

void gfx_clear_surface(DWORD flags,D3DCOLOR color,float depth) {
    bind_scene();glEnable(GL_SCISSOR_TEST);
    RECT area{LONG(viewport.X),LONG(viewport.Y),LONG(viewport.X+viewport.Width),LONG(viewport.Y+viewport.Height)};
    if(render_state[D3DRS_SCISSORTESTENABLE]) {
        area.left=std::max(area.left,scissor.left);area.top=std::max(area.top,scissor.top);
        area.right=std::min(area.right,scissor.right);area.bottom=std::min(area.bottom,scissor.bottom);
    }
    glScissor(area.left,area.top,area.right-area.left,area.bottom-area.top);
    glDepthMask(GL_TRUE);glClearDepth(depth);
    glClearColor(float(color>>16&255)/255,float(color>>8&255)/255,float(color&255)/255,float(color>>24)/255);
    glClear((flags&D3DCLEAR_TARGET?GL_COLOR_BUFFER_BIT:0)|(flags&D3DCLEAR_ZBUFFER?GL_DEPTH_BUFFER_BIT:0));
}

void gfx_draw_vertices(D3DPRIMITIVETYPE type,UINT count,const void* data,UINT stride) {
    bind_scene();glViewport(viewport.X,viewport.Y,viewport.Width,viewport.Height);
    glDepthRange(viewport.MinZ,viewport.MaxZ);
    enable(GL_SCISSOR_TEST,render_state[D3DRS_SCISSORTESTENABLE]!=0);
    glScissor(scissor.left,scissor.top,scissor.right-scissor.left,scissor.bottom-scissor.top);
    enable(GL_DEPTH_TEST,render_state[D3DRS_ZENABLE]!=0);
    glDepthMask(render_state[D3DRS_ZWRITEENABLE]?GL_TRUE:GL_FALSE);
    glDepthFunc(GL_NEVER+render_state[D3DRS_ZFUNC]-1);
    glDisable(GL_CULL_FACE);
    enable(GL_BLEND,render_state[D3DRS_ALPHABLENDENABLE]!=0);
    const bool separate=render_state[D3DRS_SEPARATEALPHABLENDENABLE]!=0;
    pBlendFuncSeparate(blend_factor(render_state[D3DRS_SRCBLEND]),blend_factor(render_state[D3DRS_DESTBLEND]),
        blend_factor(render_state[separate?D3DRS_SRCBLENDALPHA:D3DRS_SRCBLEND]),
        blend_factor(render_state[separate?D3DRS_DESTBLENDALPHA:D3DRS_DESTBLEND]));
    pBlendEquationSeparate(blend_operation(render_state[D3DRS_BLENDOP]),
        blend_operation(render_state[separate?D3DRS_BLENDOPALPHA:D3DRS_BLENDOP]));
    glBindTexture(GL_TEXTURE_2D,bound_texture?bound_texture->id:0);
    if(bound_texture) {
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,sampler[D3DSAMP_MINFILTER]==D3DTEXF_POINT?GL_NEAREST:GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,sampler[D3DSAMP_MAGFILTER]==D3DTEXF_POINT?GL_NEAREST:GL_LINEAR);
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,texture_address(sampler[D3DSAMP_ADDRESSU]));
        glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,texture_address(sampler[D3DSAMP_ADDRESSV]));
    }
    pUseProgram(program);
    pUniformMatrix4fv(uniforms[World],1,GL_FALSE,&transforms[D3DTS_WORLD]._11);
    pUniformMatrix4fv(uniforms[View],1,GL_FALSE,&transforms[D3DTS_VIEW]._11);
    pUniformMatrix4fv(uniforms[Projection],1,GL_FALSE,&transforms[D3DTS_PROJECTION]._11);
    pUniformMatrix4fv(uniforms[TextureMatrix],1,GL_FALSE,&transforms[D3DTS_TEXTURE0]._11);
    pUniform4f(uniforms[Viewport],float(viewport.X),float(viewport.Y),float(viewport.Width),float(viewport.Height));
    const bool screen=(vertex_format&D3DFVF_POSITION_MASK)==D3DFVF_XYZRHW;
    pUniform1i(uniforms[Transformed],screen);
    pUniform1i(uniforms[TextureTransform],texture_stage[D3DTSS_TEXTURETRANSFORMFLAGS]==D3DTTFF_COUNT2);
    pUniform1i(uniforms[FogEnabled],render_state[D3DRS_FOGENABLE]!=0);
    pUniform1i(uniforms[FogRange],render_state[D3DRS_RANGEFOGENABLE]!=0);
    pUniform1f(uniforms[FogStart],as_float(render_state[D3DRS_FOGSTART]));
    pUniform1f(uniforms[FogEnd],as_float(render_state[D3DRS_FOGEND]));
    color_uniform(FogColor,render_state[D3DRS_FOGCOLOR]);color_uniform(Factor,render_state[D3DRS_TEXTUREFACTOR]);
    pUniform1i(uniforms[HasTexture],bound_texture!=nullptr);
    pUniform1i(uniforms[ColorOp],texture_stage[D3DTSS_COLOROP]);
    pUniform1i(uniforms[ColorArg1],texture_stage[D3DTSS_COLORARG1]);
    pUniform1i(uniforms[ColorArg2],texture_stage[D3DTSS_COLORARG2]);
    pUniform1i(uniforms[AlphaOp],texture_stage[D3DTSS_ALPHAOP]);
    pUniform1i(uniforms[AlphaArg1],texture_stage[D3DTSS_ALPHAARG1]);
    pUniform1i(uniforms[AlphaArg2],texture_stage[D3DTSS_ALPHAARG2]);
    pUniform1i(uniforms[AlphaTest],render_state[D3DRS_ALPHATESTENABLE]!=0);
    pUniform1f(uniforms[AlphaRef],float(render_state[D3DRS_ALPHAREF]));
    const GLenum topologies[]={0,GL_POINTS,GL_LINES,GL_LINE_STRIP,GL_TRIANGLES,GL_TRIANGLE_STRIP,GL_TRIANGLE_FAN};
    const UINT vertex_count=type==D3DPT_TRIANGLELIST?count*3:type==D3DPT_LINESTRIP?count+1:count+2;
    pBindVertexArray(vertex_array);pBindBuffer(GL_ARRAY_BUFFER,vertices);
    pBufferData(GL_ARRAY_BUFFER,vertex_count*stride,data,GL_STREAM_DRAW);
    pEnableVertexAttribArray(0);pVertexAttribPointer(0,screen?4:3,GL_FLOAT,GL_FALSE,stride,nullptr);
    uintptr_t offset=screen?16:12;
    if(vertex_format&D3DFVF_DIFFUSE) {
        pEnableVertexAttribArray(1);pVertexAttribPointer(1,4,GL_UNSIGNED_BYTE,GL_TRUE,stride,reinterpret_cast<void*>(offset));offset+=4;
    } else {pDisableVertexAttribArray(1);pVertexAttrib4f(1,1,1,1,1);}
    if(vertex_format&D3DFVF_TEX1) {
        pEnableVertexAttribArray(2);pVertexAttribPointer(2,2,GL_FLOAT,GL_FALSE,stride,reinterpret_cast<void*>(offset));
    } else {pDisableVertexAttribArray(2);pVertexAttrib4f(2,0,0,0,1);}
    glDrawArrays(topologies[type],0,vertex_count);
}

HRESULT gfx_read_scene(uint32_t* pixels,uint32_t& width,uint32_t& height) {
    width=scene->width;height=scene->height;
    pBindFramebuffer(GL_READ_FRAMEBUFFER,framebuffer(scene));
    glReadPixels(0,0,width,height,GL_BGRA,GL_UNSIGNED_BYTE,pixels);
    return S_OK;
}

void gfx_copy_scene_texture(void* handle,const RECT& destination,const RECT& source,bool opaque) {
    auto* texture=static_cast<Texture*>(handle);
    const int source_width=source.right-source.left,source_height=source.bottom-source.top;
    const int width=destination.right-destination.left,height=destination.bottom-destination.top;
    std::vector<uint32_t> input(size_t(source_width)*source_height),output(size_t(width)*height);
    pBindFramebuffer(GL_READ_FRAMEBUFFER,framebuffer(scene));
    glReadPixels(source.left,source.top,source_width,source_height,GL_BGRA,GL_UNSIGNED_BYTE,input.data());
    for(int y=0;y<height;++y)for(int x=0;x<width;++x) {
        // D3DX_FILTER_POINT maps the destination's integer coordinate; GL's
        // blit uses pixel centres and selects different texels when scaling.
        uint32_t pixel=input[size_t(y*source_height/height)*source_width+x*source_width/width];
        if(opaque)pixel|=0xff000000u;
        if(texture->format==D3DFMT_A4R4G4B4)pixel=((pixel>>4)&0x0f0f0f0f)*17u;
        output[size_t(y)*width+x]=pixel;
    }
    glBindTexture(GL_TEXTURE_2D,texture->id);
    glTexSubImage2D(GL_TEXTURE_2D,0,destination.left,destination.top,width,height,GL_BGRA,GL_UNSIGNED_BYTE,output.data());
    bind_scene();
}
const void* gfx_sample_scene() {
    anm_flush_batch();
    pBindFramebuffer(GL_DRAW_FRAMEBUFFER,framebuffer(sample));
    pBindFramebuffer(GL_READ_FRAMEBUFFER,framebuffer(scene));glDisable(GL_SCISSOR_TEST);
    pBlitFramebuffer(0,0,scene->width,scene->height,0,0,sample->width,sample->height,GL_COLOR_BUFFER_BIT,GL_NEAREST);
    bind_scene();
    viewport={0,0,DWORD(scene->width),DWORD(scene->height),0,1};
    render_state[D3DRS_SCISSORTESTENABLE]=FALSE;render_state[D3DRS_ZENABLE]=FALSE;
    render_state[D3DRS_CULLMODE]=D3DCULL_NONE;
    render_state[D3DRS_ALPHABLENDENABLE]=render_state[D3DRS_ALPHATESTENABLE]=TRUE;
    render_state[D3DRS_SRCBLENDALPHA]=D3DBLEND_SRCALPHA;
    render_state[D3DRS_DESTBLENDALPHA]=D3DBLEND_ONE;render_state[D3DRS_BLENDOPALPHA]=D3DBLENDOP_ADD;
    texture_stage[D3DTSS_COLOROP]=texture_stage[D3DTSS_ALPHAOP]=D3DTOP_MODULATE;
    texture_stage[D3DTSS_COLORARG1]=texture_stage[D3DTSS_ALPHAARG1]=D3DTA_TEXTURE;
    vertex_format=D3DFVF_XYZRHW|D3DFVF_TEX1;
    anm_reset_blend_cache();anm_flush_batch();gfx_set_texture(nullptr);
    return sample;
}

namespace {
struct PixelLayout {D3DFORMAT format;int bytes;};
const PixelLayout layouts[]={{D3DFMT_UNKNOWN,0},{D3DFMT_A8R8G8B8,4},{D3DFMT_UNKNOWN,0},
    {D3DFMT_R5G6B5,2},{D3DFMT_UNKNOWN,0},{D3DFMT_A4R4G4B4,2},{D3DFMT_UNKNOWN,0},{D3DFMT_L8,1}};

uint32_t unpack_pixel(const uint8_t* input,D3DFORMAT format) {
    if(format==D3DFMT_A8R8G8B8) {uint32_t value;std::memcpy(&value,input,4);return value;}
    if(format==D3DFMT_L8)return 0xff000000u|uint32_t(*input)*0x010101u;
    uint16_t value;std::memcpy(&value,input,2);
    if(format==D3DFMT_A4R4G4B4)
        return ((uint32_t(value>>12)<<24)|((value>>8&15)<<16)|((value>>4&15)<<8)|(value&15))*17u;
    const uint32_t r=value>>11,g=value>>5&63,b=value&31;
    return 0xff000000u|((r<<3|r>>2)<<16)|((g<<2|g>>4)<<8)|(b<<3|b>>2);
}
void pack_pixel(uint8_t* output,D3DFORMAT format,uint32_t value) {
    if(format==D3DFMT_A8R8G8B8) {std::memcpy(output,&value,4);return;}
    if(format==D3DFMT_L8){*output=uint8_t(value>>16);return;}
    const uint16_t packed=format==D3DFMT_A4R4G4B4?
        uint16_t((value>>16&0xf000)|(value>>12&0xf00)|(value>>8&0xf0)|(value>>4&15)):
        uint16_t((value>>8&0xf800)|(value>>5&0x7e0)|(value>>3&31));
    std::memcpy(output,&packed,2);
}
std::vector<uint32_t> expand_pixels(const uint8_t* data,int width,int height,PixelLayout layout) {
    std::vector<uint32_t> result(size_t(width)*height);
    for(size_t i=0;i<result.size();++i)result[i]=unpack_pixel(data+i*layout.bytes,layout.format);
    return result;
}
std::vector<uint8_t> decode_image(const void* data,size_t size,PixelLayout layout,int& width,int& height) {
    int channels;
    uint8_t* decoded=stbi_load_from_memory(static_cast<const stbi_uc*>(data),int(size),&width,&height,&channels,4);
    if(!decoded)return {};
    std::vector<uint8_t> result(size_t(width)*height*layout.bytes);
    for(int i=0;i<width*height;++i) {
        const auto* pixel=decoded+i*4;
        const uint32_t color=uint32_t(pixel[3])<<24|uint32_t(pixel[0])<<16|uint32_t(pixel[1])<<8|pixel[2];
        pack_pixel(result.data()+i*layout.bytes,layout.format,color);
    }
    stbi_image_free(decoded);
    return result;
}

struct Weight {int destination;float value;};
std::vector<std::vector<Weight>> triangle_weights(int source,int destination) {
    // Integrate the two linear halves of each source pixel's tent over each
    // destination cell. MIRROR_U/V extend the edge pixel, rather than wrapping.
    std::vector<std::vector<Weight>> result(source);
    const float scale=float(destination)/source,half_step=0.5f/scale;
    for(int sample=0;sample<source;++sample) {
        for(int half=0;half<2;++half) {
            const float origin=float(sample+half)-0.5f;
            const float lower=std::max(0.0f,origin*scale),upper=std::min(float(destination),(origin+1)*scale);
            for(int pixel=int(std::floor(lower));pixel<upper;++pixel) {
                const float start=std::max(float(pixel),lower),end=std::min(float(pixel+1),upper);
                float slope=origin<0?1.0f:origin+1>=source?0.0f:(end+start)*half_step-origin;
                if(half)slope=1-slope;
                const float weight=(end-start)*slope;
                auto& weights=result[sample];
                if(!weights.empty()&&weights.back().destination==pixel)weights.back().value+=weight;
                else weights.push_back({pixel,weight});
            }
        }
        auto& weights=result[sample];
        weights.erase(std::remove_if(weights.begin(),weights.end(),[](const Weight& w){return w.value<=0.00001f;}),weights.end());
    }
    return result;
}

std::vector<uint8_t> crop_image(const std::vector<uint8_t>& input,int source_width,int source_height,
                               const RECT& source,int width,int height,PixelLayout layout,bool triangle) {
    std::vector<uint8_t> output(size_t(width)*height*layout.bytes);
    const int source_w=source.right-source.left,source_h=source.bottom-source.top;
    if(!triangle) {
        // D3DX_FILTER_NONE copies without rescaling and clears the unused area.
        for(int y=0;y<std::min(height,source_h);++y)
            std::memcpy(output.data()+size_t(y)*width*layout.bytes,
                input.data()+(size_t(y+source.top)*source_width+source.left)*layout.bytes,
                size_t(std::min(width,source_w))*layout.bytes);
        return output;
    }
    auto horizontal=triangle_weights(source_w,width),vertical=triangle_weights(source_h,height);
    std::vector<float> accumulated(size_t(width)*height*4);
    const int masks[4]={layout.format==D3DFMT_R5G6B5?31:layout.format==D3DFMT_A4R4G4B4?15:255,
        layout.format==D3DFMT_R5G6B5?63:layout.format==D3DFMT_A4R4G4B4?15:255,
        layout.format==D3DFMT_R5G6B5?31:layout.format==D3DFMT_A4R4G4B4?15:255,
        layout.format==D3DFMT_A4R4G4B4?15:255};
    for(int sy=0;sy<source_h;++sy)for(int sx=0;sx<source_w;++sx) {
        const uint8_t* input_pixel=input.data()+(size_t(sy+source.top)*source_width+sx+source.left)*layout.bytes;
        uint32_t packed=0;std::memcpy(&packed,input_pixel,layout.bytes);
        float channels[4];
        for(int c=0;c<4;++c) {
            const int shift=layout.format==D3DFMT_A4R4G4B4?c*4:
                layout.format==D3DFMT_R5G6B5?(c==0?0:c==1?5:11):c*8;
            const int level=(layout.format==D3DFMT_R5G6B5||layout.format==D3DFMT_L8)&&c==3?255:
                layout.format==D3DFMT_L8?packed&255:(packed>>shift)&masks[c];
            channels[c]=level*(1.0f/masks[c]);
        }
        for(const auto& wy:vertical[sy])for(const auto& wx:horizontal[sx]) {
            float* target=accumulated.data()+(size_t(wy.destination)*width+wx.destination)*4;
            const float weight=wx.value*wy.value;
            for(int c=0;c<4;++c)target[c]+=channels[c]*weight;
        }
    }
    for(int i=0;i<width*height;++i) {
        uint32_t color=0;
        for(int c=0;c<4;++c) {
            const int level=std::clamp(int(double(accumulated[size_t(i)*4+c])*masks[c]+0.5),0,masks[c]);
            color|=uint32_t((level*255+masks[c]/2)/masks[c])<<(c*8);
        }
        pack_pixel(output.data()+size_t(i)*layout.bytes,layout.format,color);
    }
    return output;
}
}

int32_t gfx_upload_anm_segment(const AnmSegment& segment,void*& handle) {
    const auto& header=*segment.header;
    const PixelLayout layout=layouts[header.format];
    int width=header.width,height=header.height;
    std::vector<uint8_t> pixels;
    if(!header.has_data&&segment.name[0]!='@') {
        int source_width,source_height;
        auto source=decode_image(segment.external_data,segment.external_size,layout,source_width,source_height);
        if(source.empty()){storage_log("anm: image upload failed %s",segment.name);return -1;}
        gfx_fill_transparent_rgb(source.data(),source_width,source_height,source_width*layout.bytes,layout.format);
        const bool low_res=header.low_res_scale&&render_scale<2;
        if(low_res){width=int(width*render_scale*0.5f);height=int(height*render_scale*0.5f);}
        if(source_width!=header.width||source_height!=header.height||low_res) {
            const LONG x=int16_t(header.x),y=int16_t(header.y);
            const RECT source_rect{x,y,std::min<LONG>(source_width,x+header.width),std::min<LONG>(source_height,y+header.height)};
            pixels=crop_image(source,source_width,source_height,source_rect,width,height,layout,low_res);
        } else pixels=std::move(source);
        gfx_fill_transparent_rgb(pixels.data(),width,height,width*layout.bytes,layout.format);
    } else {
        pixels.resize(size_t(width)*height*layout.bytes);
        const auto* thtx=reinterpret_cast<const AnmThxHeader*>(segment.thtx);
        if(thtx)for(int y=0;y<thtx->height;++y)
            std::memcpy(pixels.data()+size_t(y)*width*layout.bytes,thtx->data+size_t(y)*thtx->width*layout.bytes,thtx->width*layout.bytes);
    }
    auto expanded=expand_pixels(pixels.data(),width,height,layout);
    handle=create_texture(width,height,layout.format,expanded.data());
    return 0;
}

void gfx_load_texture_image(void* handle,const void* data,size_t size) {
    auto* texture=static_cast<Texture*>(handle);
    const PixelLayout layout{texture->format,texture->format==D3DFMT_A8R8G8B8?4:texture->format==D3DFMT_L8?1:2};
    int width,height;auto pixels=decode_image(data,size,layout,width,height);
    const RECT source{0,0,width,height};
    pixels=crop_image(pixels,width,height,source,texture->width,texture->height,layout,false);
    gfx_fill_transparent_rgb(pixels.data(),texture->width,texture->height,texture->width*layout.bytes,layout.format);
    auto expanded=expand_pixels(pixels.data(),texture->width,texture->height,layout);
    glBindTexture(GL_TEXTURE_2D,texture->id);
    glTexSubImage2D(GL_TEXTURE_2D,0,0,0,texture->width,texture->height,GL_BGRA,GL_UNSIGNED_BYTE,expanded.data());
}
void gfx_texture_size(const void* handle,uint32_t& width,uint32_t& height) {
    const auto* texture=static_cast<const Texture*>(handle);width=texture->width;height=texture->height;
}
void* gfx_create_text_texture(int width,int height) {return create_texture(width,height,D3DFMT_A4R4G4B4);}
void gfx_write_text_texture(const void* handle,const float* uv,const uint16_t* pixels,int stride) {
    const auto* texture=static_cast<const Texture*>(handle);
    const int x=int(uv[0]*texture->width),y=int(uv[1]*texture->height);
    const int width=int(uv[6]*texture->width)-x,height=int(uv[7]*texture->height)-y;
    std::vector<uint32_t> expanded(size_t(width)*height);
    for(int row=0;row<height;++row)for(int column=0;column<width;++column)
        expanded[size_t(row)*width+column]=unpack_pixel(reinterpret_cast<const uint8_t*>(pixels+row*stride+column),D3DFMT_A4R4G4B4);
    glBindTexture(GL_TEXTURE_2D,texture->id);
    glTexSubImage2D(GL_TEXTURE_2D,0,x,y,width,height,GL_BGRA,GL_UNSIGNED_BYTE,expanded.data());
}
