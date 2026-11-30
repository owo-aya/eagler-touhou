#include "platform/gfx.h"
#include "platform/app.h"
#include "platform/texture_pixels.h"
#include "presentation/anm.h"
#include "resources/anm_file.h"
#include "stage/background.h"
#include "storage/storage.h"
#include "dev/compare.h"
#include "core/app.h"
#include "core/x87.h"
#include <SDL3/SDL.h>
#if defined(__EMSCRIPTEN__)
#include <emscripten.h>
#include <GLES3/gl3.h>
#include "platform/web_presentation.h"
#include <array>
#include <atomic>
#include <mutex>
#include <unordered_map>
#else
#include <SDL3/SDL_opengl.h>
#include <SDL3/SDL_opengl_glext.h>
#endif
#include <algorithm>
#include <bit>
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
#if defined(__EMSCRIPTEN__)
#define DECLARE_GL(type,name) constexpr auto p##name = gl##name;
#else
#define DECLARE_GL(type,name) type p##name;
#endif
GL_FUNCTIONS(DECLARE_GL)
#undef DECLARE_GL

struct Texture {
    GLuint id=0,framebuffer=0;
    int width,height;
    GfxPixelFormat format;
    int references=1;
#ifdef __EMSCRIPTEN__
    GLint sampling[4]{GL_LINEAR,GL_LINEAR,GL_REPEAT,GL_REPEAT};
    // A renderbuffer name can be reused after a depth surface is released.
    uint64_t attached_depth=0;
#endif
};
struct Depth {
    GLuint id;
    int references=1;
#ifdef __EMSCRIPTEN__
    uint64_t serial;
#endif
};
SDL_GLContext context;
void* window_handle;
Texture *scene, *layer_textures[2], *bound_texture, *draw_target;
Texture* window_backbuffer;
Depth* depth_surface;
GLuint program,vertices,vertex_array;
unsigned char last_world_quad[4 * 5 * sizeof(float)];
bool stream_has_world_quad;
float render_scale=1;
int presentation_width,presentation_height;
bool reset_pending,interval_one,raster_wait;
uint32_t render_state[256],texture_stage[33],sampler[14],vertex_format;
GfxMatrix transforms[257];
GfxViewport viewport;
GfxRect scissor;
enum Uniform {
    World,View,Projection,TextureMatrix,Viewport,Transformed,TextureTransform,
    FogEnabled,FogRange,FogStart,FogEnd,FogColor,HasTexture,Factor,
    ColorOp,ColorArg1,ColorArg2,AlphaOp,AlphaArg1,AlphaArg2,AlphaTest,AlphaThreshold,UniformCount
};
GLint uniforms[UniformCount];

#ifdef __EMSCRIPTEN__
// Cache the values submitted to GL. Interpolation can replace the emulated
// state wholesale between draws, so setters alone cannot track GL changes.
struct DrawUniforms {
    bool initialized=false;
    GfxMatrix matrices[4]{};
    uint32_t viewport[4]{};
    uint32_t values[UniformCount]{};
} draw_uniforms;
uint64_t next_depth_serial=1;
unsigned enabled_attributes=0;
GLuint active_texture=0, active_array_buffer=0;
uint32_t stream_format=0, stream_stride=0;
GLuint read_framebuffer=0, draw_framebuffer=0;
struct RasterState {
    bool scissor_test=false, depth_test=false, depth_write=true, blend=false;
    std::array<GLint,4> viewport{-1,-1,-1,-1};
    std::array<GLint,4> scissor{-1,-1,-1,-1};
    float min_depth=0, max_depth=1;
    GLenum depth_func=GL_LESS;
    std::array<GLenum,4> blend_func{GL_ONE,GL_ZERO,GL_ONE,GL_ZERO};
    std::array<GLenum,2> blend_equation{GL_FUNC_ADD,GL_FUNC_ADD};
} raster;

constexpr const char* shader_header="#version 300 es\nprecision highp float;\nprecision highp int;\n";
#else
constexpr const char* shader_header="#version 330 core\n";
#endif
constexpr const char* vertex_source=R"GLSL(
layout(location=0) in vec4 position;
layout(location=1) in vec4 color;
layout(location=2) in vec2 texcoord;
#ifdef GL_ES
layout(location=3) in vec2 previousOffset;
uniform float previousWeight;
#endif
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
#ifdef GL_ES
    gl_Position.xy += previousWeight * previousOffset * (2.0 / viewport.zw) * gl_Position.w;
#endif
    vertexColor=color.bgra;
    textureUV=textureTransform&&!transformed?(textureMatrix*vec4(texcoord,1.0,0.0)).xy:texcoord;
    float distance=fogRange?length(eye.xyz):abs(eye.z);
    vertexFog=fogEnabled&&!transformed?(fogEnd-distance)/(fogEnd-fogStart):1.0;
})GLSL";
constexpr const char* fragment_source=R"GLSL(
in vec4 vertexColor;
in vec2 textureUV;
in float vertexFog;
uniform sampler2D image;
uniform bool hasTexture,alphaTest,fogEnabled;
uniform float alphaThreshold;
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
    if(alphaTest && pixel.a<alphaThreshold)discard;
    // D3D9 saturates the linear fog factor after perspective interpolation.
    if(fogEnabled)pixel.rgb=mix(fogColor.rgb,pixel.rgb,clamp(vertexFog,0.0,1.0));
})GLSL";

GLuint compile_shader(GLenum kind,const char* source) {
    GLuint shader=pCreateShader(kind);
    const char* parts[]={shader_header,source};
    pShaderSource(shader,2,parts,nullptr);pCompileShader(shader);
    char message[2048];GLsizei length;
    pGetShaderInfoLog(shader,sizeof(message),&length,message);
    if(length)storage_log("OpenGL shader: %s",message);
    return shader;
}

#ifdef __EMSCRIPTEN__
uint32_t swap_red_blue(uint32_t argb) {
    return (argb&0xff00ff00u)|((argb&0xffu)<<16)|((argb>>16)&0xffu);
}
#endif

// Game pixels are little-endian ARGB. WebGL2 accepts RGBA or the native
// packed texel type for these sized formats; it has no desktop BGRA upload.
void write_pixels(GfxPixelFormat format,int x,int y,int width,int height,const uint32_t* pixels) {
#ifdef __EMSCRIPTEN__
    const size_t count=size_t(width)*height;
    if(format==GfxRgb565 || format==GfxArgb4444) {
        std::vector<uint16_t> packed(count);
        for(size_t i=0;i<count;++i) {
            const uint32_t color=pixels[i];
            if(format==GfxRgb565)
                packed[i]=uint16_t(((color>>8)&0xf800)|((color>>5)&0x7e0)|((color>>3)&0x1f));
            else
                packed[i]=uint16_t(((color>>8)&0xf000)|((color>>4)&0xf00)|(color&0xf0)|(color>>28));
        }
        glTexSubImage2D(GL_TEXTURE_2D,0,x,y,width,height,format==GfxRgb565?GL_RGB:GL_RGBA,
            format==GfxRgb565?GL_UNSIGNED_SHORT_5_6_5:GL_UNSIGNED_SHORT_4_4_4_4,packed.data());
    } else {
        std::vector<uint32_t> rgba(count);
        std::transform(pixels,pixels+count,rgba.begin(),swap_red_blue);
        glTexSubImage2D(GL_TEXTURE_2D,0,x,y,width,height,GL_RGBA,GL_UNSIGNED_BYTE,rgba.data());
    }
#else
    glTexSubImage2D(GL_TEXTURE_2D,0,x,y,width,height,GL_BGRA,GL_UNSIGNED_BYTE,pixels);
#endif
}

void read_pixels(int x,int y,int width,int height,uint32_t* pixels) {
#ifdef __EMSCRIPTEN__
    glReadPixels(x,y,width,height,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
    std::transform(pixels,pixels+size_t(width)*height,pixels,swap_red_blue);
#else
    glReadPixels(x,y,width,height,GL_BGRA,GL_UNSIGNED_BYTE,pixels);
#endif
}

void bind_texture(GLuint id) {
#ifdef __EMSCRIPTEN__
    if (active_texture == id) return;
    active_texture = id;
#endif
    glBindTexture(GL_TEXTURE_2D,id);
}
void bind_vertex_buffer(GLuint id) {
#ifdef __EMSCRIPTEN__
    if (active_array_buffer == id) return;
    active_array_buffer = id;
#endif
    pBindBuffer(GL_ARRAY_BUFFER,id);
}

Texture* create_texture(int width,int height,GfxPixelFormat format,const uint32_t* pixels=nullptr) {
    auto* texture=new Texture{0,0,width,height,format};
    glGenTextures(1,&texture->id);bind_texture(texture->id);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MIN_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_MAG_FILTER,GL_LINEAR);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_S,GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D,GL_TEXTURE_WRAP_T,GL_REPEAT);
    const GLint internal_format=format==GfxArgb4444?GL_RGBA4:
        format==GfxRgb565?GL_RGB565:GL_RGBA8;
#ifdef __EMSCRIPTEN__
    glTexStorage2D(GL_TEXTURE_2D,1,internal_format,width,height);
    if(pixels)write_pixels(format,0,0,width,height,pixels);
#else
    glTexImage2D(GL_TEXTURE_2D,0,internal_format,width,height,0,GL_BGRA,GL_UNSIGNED_BYTE,pixels);
#endif
    return texture;
}

void bind_framebuffer(GLenum target,GLuint framebuffer) {
#ifdef __EMSCRIPTEN__
    const bool read=target!=GL_DRAW_FRAMEBUFFER;
    const bool draw=target!=GL_READ_FRAMEBUFFER;
    if((!read||read_framebuffer==framebuffer)&&(!draw||draw_framebuffer==framebuffer))return;
    if(read)read_framebuffer=framebuffer;
    if(draw)draw_framebuffer=framebuffer;
#endif
    pBindFramebuffer(target,framebuffer);
}

GLuint framebuffer(Texture* texture) {
    if(!texture->framebuffer) {
        pGenFramebuffers(1,&texture->framebuffer);
        bind_framebuffer(GL_FRAMEBUFFER,texture->framebuffer);
        pFramebufferTexture2D(GL_FRAMEBUFFER,GL_COLOR_ATTACHMENT0,GL_TEXTURE_2D,texture->id,0);
    }
    return texture->framebuffer;
}

// TH18 uses D3DCMP_GREATEREQUAL with an A8 reference of 1. Find the first
// fragment alpha that this context actually stores as a nonzero RGBA8 byte.
float measure_alpha_threshold() {
    constexpr int samples=256;
    const GLuint vertex=compile_shader(GL_VERTEX_SHADER,R"GLSL(
void main() {
    vec2 p=vec2((gl_VertexID<<1)&2,gl_VertexID&2);
    gl_Position=vec4(p*2.0-1.0,0.0,1.0);
})GLSL");
    const GLuint fragment=compile_shader(GL_FRAGMENT_SHADER,R"GLSL(
uniform int lowerBits,stepBits;
out vec4 pixel;
void main() {
    int bits=lowerBits+(int(gl_FragCoord.x)+1)*stepBits;
    pixel=vec4(0.0,0.0,0.0,intBitsToFloat(bits));
})GLSL");
    const GLuint probe=pCreateProgram();
    pAttachShader(probe,vertex);pAttachShader(probe,fragment);pLinkProgram(probe);
    pUseProgram(probe);
    const GLint lower_uniform=pGetUniformLocation(probe,"lowerBits");
    const GLint step_uniform=pGetUniformLocation(probe,"stepBits");
    Texture* target=create_texture(samples,1,GfxArgb8888);
    bind_framebuffer(GL_FRAMEBUFFER,framebuffer(target));
    glViewport(0,0,samples,1);

    // Positive float bit patterns are ordered. Each strip narrows the interval
    // (lower, upper] by a factor of 256, down to adjacent representable floats.
    int lower=0,upper=std::bit_cast<int>(1.0f/255.0f);
    GLubyte pixels[samples*4];
    while(upper-lower>1) {
        const int step=(upper-lower+samples-1)/samples;
        pUniform1i(lower_uniform,lower);pUniform1i(step_uniform,step);
        glDrawArrays(GL_TRIANGLES,0,3);
        glReadPixels(0,0,samples,1,GL_RGBA,GL_UNSIGNED_BYTE,pixels);
        int first=0;
        while(first<samples-1 && pixels[4*first+3]==0)++first;
        lower+=first*step;
        upper=std::min(upper,lower+step);
    }
    bind_framebuffer(GL_FRAMEBUFFER,0);
    gfx_release_texture(target);
    pDeleteShader(vertex);pDeleteShader(fragment);pDeleteProgram(probe);
    return std::bit_cast<float>(upper);
}

void attach_depth(GLenum target,Texture* texture,Depth* depth) {
#ifdef __EMSCRIPTEN__
    const uint64_t serial=depth?depth->serial:0;
    if(texture->attached_depth==serial)return;
    texture->attached_depth=serial;
#endif
    pFramebufferRenderbuffer(target,GL_DEPTH_ATTACHMENT,GL_RENDERBUFFER,depth?depth->id:0);
}

void bind_scene() {
    bind_framebuffer(GL_FRAMEBUFFER,framebuffer(draw_target));
    attach_depth(GL_FRAMEBUFFER,draw_target,depth_surface);
}

void reset_state() {
    std::memset(render_state,0,sizeof(render_state));
    std::memset(texture_stage,0,sizeof(texture_stage));
    std::memset(sampler,0,sizeof(sampler));
    render_state[GfxDepthTest]=true;render_state[GfxDepthWrite]=true;
    render_state[GfxDepthCompare]=GfxLessEqual;render_state[GfxTextureFactor]=0xffffffff;
    texture_stage[GfxColorOperation]=GfxModulate;
    texture_stage[GfxAlphaOperation]=GfxSelectArgument1;
    texture_stage[GfxColorArgument1]=texture_stage[GfxAlphaArgument1]=GfxTexture;
    texture_stage[GfxColorArgument2]=texture_stage[GfxAlphaArgument2]=GfxCurrent;
    for(auto& matrix:transforms) {
        matrix={};matrix._11=matrix._22=matrix._33=matrix._44=1;
    }
    gfx_initialize_anm_state();
}

void create_scene() {
    render_scale=platform_display_scale();
    scene=create_texture(int(640*render_scale),int(480*render_scale),GfxArgb8888);
    draw_target = scene;
    for (Texture*& layer : layer_textures) {
        layer = create_texture(scene->width, scene->height, GfxArgb8888);
        framebuffer(layer);
    }
    auto* depth = gfx_create_depth_surface(scene->width, scene->height);
    gfx_set_depth_surface(depth);
    gfx_release_depth_surface(depth);
    viewport={0,0,uint32_t(scene->width),uint32_t(scene->height),0,1};
    gfx_create_camera_state();
}

void release_scene() {
#ifdef __EMSCRIPTEN__
    web_presentation::begin(false,true);
#endif
    gfx_set_texture(nullptr);
    gfx_set_depth_surface(nullptr);
    gfx_release_camera_state();
    if(window_backbuffer) {
        gfx_release_texture(window_backbuffer);
        window_backbuffer=nullptr;
    }
    gfx_release_texture(scene);
    for (Texture* layer : layer_textures) gfx_release_texture(layer);
}

void enable(GLenum state,bool value) {if(value)glEnable(state);else glDisable(state);}
void set_scissor_test(bool enabled) {
#ifdef __EMSCRIPTEN__
    if(raster.scissor_test==enabled)return;
    raster.scissor_test=enabled;
#endif
    enable(GL_SCISSOR_TEST,enabled);
}
void set_scissor_box(const GfxRect& area) {
#ifdef __EMSCRIPTEN__
    const std::array<GLint,4> box{area.left,area.top,area.right-area.left,area.bottom-area.top};
    if(raster.scissor==box)return;
    raster.scissor=box;
#endif
    glScissor(area.left,area.top,area.right-area.left,area.bottom-area.top);
}
void set_depth_write(bool enabled) {
#ifdef __EMSCRIPTEN__
    if(raster.depth_write==enabled)return;
    raster.depth_write=enabled;
#endif
    glDepthMask(enabled?GL_TRUE:GL_FALSE);
}
float as_float(uint32_t value) {float result;std::memcpy(&result,&value,4);return result;}
bool uniform_changed(Uniform field,uint32_t value) {
#ifdef __EMSCRIPTEN__
    auto& previous=draw_uniforms.values[field];
    if(draw_uniforms.initialized&&previous==value)return false;
    previous=value;
#endif
    return true;
}
void integer_uniform(Uniform field,uint32_t value) {
    if(uniform_changed(field,value))pUniform1i(uniforms[field],value);
}
void matrix_uniform(Uniform field,const GfxMatrix& matrix) {
#ifdef __EMSCRIPTEN__
    auto& previous=draw_uniforms.matrices[field];
    if(draw_uniforms.initialized&&std::memcmp(&previous,&matrix,sizeof(matrix))==0)return;
    previous=matrix;
#endif
    pUniformMatrix4fv(uniforms[field],1,GL_FALSE,&matrix._11);
}
void viewport_uniform() {
#ifdef __EMSCRIPTEN__
    const uint32_t region[]{viewport.X,viewport.Y,viewport.Width,viewport.Height};
    if(draw_uniforms.initialized&&std::memcmp(draw_uniforms.viewport,region,sizeof(region))==0)return;
    std::memcpy(draw_uniforms.viewport,region,sizeof(region));
#endif
    pUniform4f(uniforms[Viewport],float(viewport.X),float(viewport.Y),float(viewport.Width),float(viewport.Height));
}
void color_uniform(Uniform field,uint32_t color) {
    if(!uniform_changed(field,color))return;
    pUniform4f(uniforms[field],float(color>>16&255)/255,float(color>>8&255)/255,
               float(color&255)/255,float(color>>24)/255);
}
GLenum blend_factor(uint32_t value) {
    const GLenum factors[]={0,GL_ZERO,GL_ONE,GL_SRC_COLOR,GL_ONE_MINUS_SRC_COLOR,
        GL_SRC_ALPHA,GL_ONE_MINUS_SRC_ALPHA,GL_DST_ALPHA,GL_ONE_MINUS_DST_ALPHA,
        GL_DST_COLOR,GL_ONE_MINUS_DST_COLOR,GL_SRC_ALPHA_SATURATE};
    return factors[value];
}
GLenum blend_operation(uint32_t value) {
    const GLenum operations[]={0,GL_FUNC_ADD,GL_FUNC_SUBTRACT,GL_FUNC_REVERSE_SUBTRACT,GL_MIN,GL_MAX};
    return operations[value];
}
void apply_raster_state() {
    const bool depth_test=render_state[GfxDepthTest]!=0;
    const GLenum depth_func=GL_NEVER+render_state[GfxDepthCompare]-1;
    const bool blend=render_state[GfxBlend]!=0;
    const bool separate=render_state[GfxSeparateAlphaBlend]!=0;
    const GLenum source=blend_factor(render_state[GfxSourceBlend]);
    const GLenum destination=blend_factor(render_state[GfxDestinationBlend]);
    const GLenum source_alpha=blend_factor(render_state[separate?GfxSourceAlphaBlend:GfxSourceBlend]);
    const GLenum destination_alpha=blend_factor(render_state[separate?GfxDestinationAlphaBlend:GfxDestinationBlend]);
    const GLenum blend_rgb=blend_operation(render_state[GfxBlendOperation]);
    const GLenum blend_alpha=blend_operation(render_state[separate?GfxAlphaBlendOperation:GfxBlendOperation]);
#ifdef __EMSCRIPTEN__
    const std::array<GLint,4> region{GLint(viewport.X),GLint(viewport.Y),GLint(viewport.Width),GLint(viewport.Height)};
    if(raster.viewport!=region) {
        glViewport(region[0],region[1],region[2],region[3]);
        raster.viewport=region;
    }
    if(raster.min_depth!=viewport.MinZ||raster.max_depth!=viewport.MaxZ) {
        glDepthRangef(viewport.MinZ,viewport.MaxZ);
        raster.min_depth=viewport.MinZ;
        raster.max_depth=viewport.MaxZ;
    }
#else
    glViewport(viewport.X,viewport.Y,viewport.Width,viewport.Height);
    glDepthRange(viewport.MinZ,viewport.MaxZ);
#endif
    set_scissor_test(render_state[GfxScissor]!=0);
    set_scissor_box(scissor);
    set_depth_write(render_state[GfxDepthWrite]!=0);
#ifdef __EMSCRIPTEN__
    if(raster.depth_test!=depth_test) {
        enable(GL_DEPTH_TEST,depth_test);
        raster.depth_test=depth_test;
    }
    if(raster.depth_func!=depth_func) {
        glDepthFunc(depth_func);
        raster.depth_func=depth_func;
    }
    if(raster.blend!=blend) {
        enable(GL_BLEND,blend);
        raster.blend=blend;
    }
    const std::array<GLenum,4> factors{source,destination,source_alpha,destination_alpha};
    if(raster.blend_func!=factors) {
        pBlendFuncSeparate(source,destination,source_alpha,destination_alpha);
        raster.blend_func=factors;
    }
    const std::array<GLenum,2> equations{blend_rgb,blend_alpha};
    if(raster.blend_equation!=equations) {
        pBlendEquationSeparate(blend_rgb,blend_alpha);
        raster.blend_equation=equations;
    }
#else
    enable(GL_DEPTH_TEST,depth_test);
    glDepthFunc(depth_func);
    glDisable(GL_CULL_FACE);
    enable(GL_BLEND,blend);
    pBlendFuncSeparate(source,destination,source_alpha,destination_alpha);
    pBlendEquationSeparate(blend_rgb,blend_alpha);
#endif
}
GLenum texture_address(uint32_t value) {
    const GLenum modes[]={0,GL_REPEAT,GL_MIRRORED_REPEAT,GL_CLAMP_TO_EDGE};
    return modes[value];
}
void apply_sampling(Texture& texture) {
    constexpr GLenum names[]{GL_TEXTURE_MIN_FILTER,GL_TEXTURE_MAG_FILTER,GL_TEXTURE_WRAP_S,GL_TEXTURE_WRAP_T};
    const GLint values[]{sampler[GfxMinFilter]==GfxPoint?GL_NEAREST:GL_LINEAR,
        sampler[GfxMagFilter]==GfxPoint?GL_NEAREST:GL_LINEAR,
        GLint(texture_address(sampler[GfxAddressU])),GLint(texture_address(sampler[GfxAddressV]))};
    for(unsigned i=0;i<4;++i) {
#ifdef __EMSCRIPTEN__
        if(texture.sampling[i]==values[i])continue;
        texture.sampling[i]=values[i];
#endif
        glTexParameteri(GL_TEXTURE_2D,names[i],values[i]);
    }
}
void set_vertex_attribute(unsigned attribute,bool enabled) {
#ifdef __EMSCRIPTEN__
    const unsigned mask=1u<<attribute;
    if(bool(enabled_attributes&mask)==enabled)return;
    enabled_attributes^=mask;
#endif
    if(enabled)pEnableVertexAttribArray(attribute);
    else {
        pDisableVertexAttribArray(attribute);
        const float component=attribute==1?1.0f:0.0f;
        pVertexAttrib4f(attribute,component,component,component,1);
    }
}
}

bool gfx_init(void* hwnd) {
    window_handle=hwnd;
    context=SDL_GL_CreateContext(platform_sdl_window());
    if(!context){storage_log("OpenGL context: %s",SDL_GetError());return false;}
#ifndef __EMSCRIPTEN__
#define LOAD_GL(type,name) p##name=reinterpret_cast<type>(SDL_GL_GetProcAddress("gl" #name));
    GL_FUNCTIONS(LOAD_GL)
#undef LOAD_GL
#endif
    storage_log("OpenGL: %s / %s",glGetString(GL_VERSION),glGetString(GL_RENDERER));
    program=pCreateProgram();
    GLuint vertex=compile_shader(GL_VERTEX_SHADER,vertex_source),fragment=compile_shader(GL_FRAGMENT_SHADER,fragment_source);
    pAttachShader(program,vertex);pAttachShader(program,fragment);pLinkProgram(program);
    pDeleteShader(vertex);pDeleteShader(fragment);
    char message[2048];GLsizei length;pGetProgramInfoLog(program,sizeof(message),&length,message);
    if(length)storage_log("OpenGL program: %s",message);
    const char* names[]={"world","view","projection","textureMatrix","viewport","transformed","textureTransform",
        "fogEnabled","fogRange","fogStart","fogEnd","fogColor","hasTexture","factor",
        "colorOp","colorArg1","colorArg2","alphaOp","alphaArg1","alphaArg2","alphaTest","alphaThreshold"};
    for(int i=0;i<UniformCount;++i)uniforms[i]=pGetUniformLocation(program,names[i]);
    pGenBuffers(1,&vertices);pGenVertexArrays(1,&vertex_array);
    pBindVertexArray(vertex_array);
    stream_has_world_quad=false;
#ifdef __EMSCRIPTEN__
    draw_uniforms = {}; // Relinking resets GL uniforms, including undrawn matrix slots, to zero.
    raster={};
    read_framebuffer=draw_framebuffer=0;
    enabled_attributes=0;
    active_texture=active_array_buffer=0;
    stream_stride=0;
    pVertexAttrib4f(1,1,1,1,1);
#endif
    glDisable(GL_DITHER);glPixelStorei(GL_UNPACK_ALIGNMENT,1);glPixelStorei(GL_PACK_ALIGNMENT,1);
    const float alpha_threshold=measure_alpha_threshold();
    pUseProgram(program);
    pUniform1f(uniforms[AlphaThreshold],alpha_threshold);
    x87_set_control(0x007f); // Original D3D CreateDevice changes the main thread's x87 control.
    create_scene();reset_state();
    return true;
}

void gfx_set_display_mode(bool,int width,int height) {
    // A zero windowed D3D9 backbuffer dimension uses the corresponding client dimension.
    SDL_GetWindowSizeInPixels(platform_sdl_window(),&presentation_width,&presentation_height);
    if(width)presentation_width=width;
    if(height)presentation_height=height;
    const auto& cfg = storage_config();
#ifdef __EMSCRIPTEN__
    // The simulation runs on its 60 Hz clock. RAF controls presentation only.
    const bool sixty_hz = true;
    interval_one = false;
#else
    const auto* desktop = SDL_GetDesktopDisplayMode(SDL_GetDisplayForWindow(platform_sdl_window()));
    const bool sixty_hz = compare_display_refresh(static_cast<int>(desktop->refresh_rate)) == 60;
    interval_one = !compare_enabled() && cfg.data[0x4d] != 3 && sixty_hz;
    SDL_GL_SetSwapInterval(interval_one ? 1 : 0);
#endif
    // 473e69/473d36: this also selects the native frame layout for laser cancellation.
    raster_wait = cfg.data[0x48] == 0 && cfg.data[0x4d] == 2 && sixty_hz;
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
    SDL_GL_DestroyContext(context);
}
bool gfx_begin() {
    if(reset_pending)return false;
    bind_scene();gfx_begin_anm_frame();return true;
}

static void blit_window(Texture* image) {
    GLuint source=framebuffer(image);
    int source_width=image->width,source_height=image->height;
    int width,height;SDL_GetWindowSizeInPixels(platform_sdl_window(),&width,&height);
    int x=0,y=0,draw_width=width,draw_height=height;
    set_scissor_test(false);
    if(presentation_width!=source_width || presentation_height!=source_height) {
        const int left=(presentation_width-source_width)/2,top=(presentation_height-source_height)/2;
        glClearColor(0,0,0,1);
        if(width==presentation_width && height==presentation_height) {
            bind_framebuffer(GL_DRAW_FRAMEBUFFER,0);
            glClear(GL_COLOR_BUFFER_BIT);
            x=left;y=top;draw_width=source_width;draw_height=source_height;
        } else {
            // D3D9 stretches the entire backbuffer, including its black margins.
            // Keeping the intermediate also preserves the sampling phase at noninteger zoom.
            if(!window_backbuffer)window_backbuffer=create_texture(presentation_width,presentation_height,GfxArgb8888);
            const GLuint target=framebuffer(window_backbuffer);
            bind_framebuffer(GL_DRAW_FRAMEBUFFER,target);
            glClear(GL_COLOR_BUFFER_BIT);
            bind_framebuffer(GL_READ_FRAMEBUFFER,source);
            pBlitFramebuffer(0,0,source_width,source_height,left,top,left+source_width,top+source_height,
                             GL_COLOR_BUFFER_BIT,GL_NEAREST);
            source=target;source_width=presentation_width;source_height=presentation_height;
        }
    }
    bind_framebuffer(GL_DRAW_FRAMEBUFFER,0);
    bind_framebuffer(GL_READ_FRAMEBUFFER,source);
    // Scene row zero represents the top, matching ANM uploads and copy RECTs.
    pBlitFramebuffer(0,0,source_width,source_height,x,height-y,x+draw_width,height-y-draw_height,
                     GL_COLOR_BUFFER_BIT,GL_NEAREST);
}
void gfx_end() {
    anm_end_batch();
#ifndef __EMSCRIPTEN__
    blit_window(scene);
#endif
    int width,height;SDL_GetWindowSizeInPixels(platform_sdl_window(),&width,&height);
    viewport={0,0,uint32_t(width),uint32_t(height),0,1};render_state[GfxScissor]=false;
}
#ifdef __EMSCRIPTEN__
namespace web_presentation {
Identity owner;
const Identity* batch;
bool recording;
static bool omit_scene_color;
Identity identify(const AnmVm* vm) {
    return vm ? Identity{vm, vm->handle, vm->script_index, vm->sprite_index} : Identity{};
}

namespace {
struct Pipeline {
    uint32_t render[256], stages[33], sampling[14], format;
    GfxMatrix world, view, projection, texture_matrix;
    GfxViewport vp;
    GfxRect clip;
    Texture *image, *target;
    Depth* depth;
    void read() {
        std::memcpy(render, render_state, sizeof(render));
        std::memcpy(stages, texture_stage, sizeof(stages));
        std::memcpy(sampling, sampler, sizeof(sampling));
        format = vertex_format;
        world = transforms[GfxWorld];
        view = transforms[GfxView];
        projection = transforms[GfxProjection];
        texture_matrix = transforms[GfxTextureMatrix];
        vp = viewport;
        clip = scissor;
        image = bound_texture;
        target = draw_target;
        depth = depth_surface;
    }
    void apply() const {
        std::memcpy(render_state, render, sizeof(render));
        std::memcpy(texture_stage, stages, sizeof(stages));
        std::memcpy(sampler, sampling, sizeof(sampling));
        vertex_format = format;
        transforms[GfxWorld] = world;
        transforms[GfxView] = view;
        transforms[GfxProjection] = projection;
        transforms[GfxTextureMatrix] = texture_matrix;
        viewport = vp;
        scissor = clip;
        bound_texture = image;
        draw_target = target;
        depth_surface = depth;
    }
};
struct Point {
    float x, y;
};
struct Position {
    float x, y, z, w;
};
Position transform(Position p, const GfxMatrix& m) {
    return {p.x * m._11 + p.y * m._21 + p.z * m._31 + p.w * m._41,
            p.x * m._12 + p.y * m._22 + p.z * m._32 + p.w * m._42,
            p.x * m._13 + p.y * m._23 + p.z * m._33 + p.w * m._43,
            p.x * m._14 + p.y * m._24 + p.z * m._34 + p.w * m._44};
}
Point screen_point(const float* p, const Pipeline& s) {
    if ((s.format & GfxPositionMask) == GfxScreenPosition)
        return {p[0], p[1]};
    const auto clip = transform(transform(transform({p[0], p[1], p[2], 1}, s.world), s.view), s.projection);
    return {s.vp.X + (clip.x / clip.w + 1) * (s.vp.Width * .5f),
            s.vp.Y + (1 - clip.y / clip.w) * (s.vp.Height * .5f)};
}
struct Shape {
    std::vector<Point> points;
    Texture* image = nullptr;
    Identity identity{};
};
struct History {
    std::vector<Shape> before, now;
    size_t draws = 0, previous_draws = 0;
    uint32_t tick = 0;
};
std::unordered_map<const AnmVm*, History> history;
std::mutex reused_lock;
std::vector<const AnmVm*> reused;
std::atomic<bool> tracking{false};
uint32_t tick;
struct Command {
    Pipeline pipeline;
    GfxPrimitive primitive{};
    unsigned count = 0, stride = 0;
    size_t data_offset = 0, motion_offset = 0;
    uint32_t clear_flags = 0, color = 0;
    float depth = 1;
};
std::vector<Command> commands;
std::vector<uint8_t> geometry;
std::vector<Point> motion;
GLuint geometry_vbo, motion_vbo;
GLint weight_uniform;
const Command* replaying;
float previous_weight;
bool has_predicted_motion;
Texture *base[3]{}, *work[3]{};
struct DepthPair {
    Depth *base = nullptr, *work = nullptr;
    uint32_t tick = 0;
};
std::unordered_map<Depth*, DepthPair> depth_copies;

void release_depth_pair(Depth* source, const DepthPair& pair) {
    gfx_release_depth_surface(pair.base);
    gfx_release_depth_surface(pair.work);
    gfx_release_depth_surface(source);
}
Texture* original(int index) {
    return index == 0 ? scene : layer_textures[index - 1];
}
Texture* work_image(Texture* image) {
    for (int i = 0; i < 3; ++i)
        if (image == original(i))
            return work[i];
    return image;
}
void copy_surface(Texture* source, Texture* dest, Depth* source_z = nullptr, Depth* dest_z = nullptr) {
    const GLuint from = framebuffer(source), to = framebuffer(dest);
    set_scissor_test(false);
    bind_framebuffer(GL_READ_FRAMEBUFFER,from);
    bind_framebuffer(GL_DRAW_FRAMEBUFFER,to);
    if (source_z) {
        attach_depth(GL_READ_FRAMEBUFFER,source,source_z);
        attach_depth(GL_DRAW_FRAMEBUFFER,dest,dest_z);
    }
    pBlitFramebuffer(0, 0, source->width, source->height, 0, 0, dest->width, dest->height,
                     source_z ? GL_DEPTH_BUFFER_BIT : GL_COLOR_BUFFER_BIT, GL_NEAREST);
}
void clear_commands() {
    for (auto& cmd : commands)
        if (cmd.pipeline.image)
            gfx_release_texture(cmd.pipeline.image);
    commands.clear();
    geometry.clear();
    motion.clear();
    has_predicted_motion = false;
}
void clear_targets() {
    for (auto& [source, pair] : depth_copies)
        release_depth_pair(source, pair);
    depth_copies.clear();
    for (int i = 0; i < 3; ++i)
        if (base[i]) {
            gfx_release_texture(base[i]);
            gfx_release_texture(work[i]);
            base[i] = work[i] = nullptr;
        }
    if (geometry_vbo) {
        pDeleteBuffers(1, &geometry_vbo);
        pDeleteBuffers(1, &motion_vbo);
        geometry_vbo = motion_vbo = 0;
    }
}
Command& record_state() {
    auto& c = commands.emplace_back();
    c.pipeline.read();
    if (bound_texture)
        ++bound_texture->references;
    if (depth_surface) {
        auto& d = depth_copies[depth_surface];
        if (!d.base) {
            ++depth_surface->references;
            d.base = static_cast<Depth*>(gfx_create_depth_surface(scene->width, scene->height));
            d.work = static_cast<Depth*>(gfx_create_depth_surface(scene->width, scene->height));
        }
        if (d.tick != tick) {
            copy_surface(draw_target, base[0], depth_surface, d.base);
            d.tick = tick;
        }
    }
    return c;
}
void record_shape(Identity id, const Pipeline& s, const uint8_t* p, unsigned count, unsigned stride,
                  Point* delta) {
    if (!id.vm || !count)
        return;
    auto& h = history[id.vm];
    if (h.tick != tick) {
        h.before.swap(h.now);
        h.previous_draws = h.draws;
        h.draws = 0;
        h.tick = tick;
    }
    const size_t occurrence = h.draws++;
    if (occurrence >= h.now.size())
        h.now.emplace_back();
    auto& shape = h.now[occurrence];
    shape.image = s.image;
    shape.identity = id;
    shape.points.clear();
    shape.points.reserve(count);
    for (unsigned i = 0; i < count; ++i)
        shape.points.push_back(screen_point(reinterpret_cast<const float*>(p + i * stride), s));
    if (occurrence >= h.previous_draws)
        return;
    const auto& old = h.before[occurrence];
    if (old.identity.handle != id.handle || old.identity.script != id.script || old.image != s.image ||
        old.points.size() != count)
        return;
    const float jump = 64 * render_scale;
    Point center_delta{};
    bool moved = false;
    for (unsigned i = 0; i < count; ++i) {
        const float dx = old.points[i].x - shape.points[i].x, dy = old.points[i].y - shape.points[i].y;
        if (!(dx * dx + dy * dy < jump * jump))
            return;
        center_delta.x += dx;
        center_delta.y += dy;
        moved |= dx != 0 || dy != 0;
    }
    if (old.identity.sprite != id.sprite) {
        const Point offset{center_delta.x / count, center_delta.y / count};
        std::fill_n(delta, count, offset);
        has_predicted_motion |= offset.x != 0 || offset.y != 0;
    } else {
        has_predicted_motion |= moved;
        for (unsigned i = 0; i < count; ++i)
            delta[i] = {old.points[i].x - shape.points[i].x, old.points[i].y - shape.points[i].y};
    }
}
void record_draw(GfxPrimitive type, unsigned primitives, const void* data, unsigned stride, unsigned count) {
    auto& cmd = record_state();
    cmd.primitive = type;
    cmd.count = primitives;
    cmd.stride = stride;
    cmd.data_offset = geometry.size();
    cmd.motion_offset = motion.size();
    const auto* bytes = static_cast<const uint8_t*>(data);
    geometry.insert(geometry.end(), bytes, bytes + size_t(count) * stride);
    motion.resize(motion.size() + count);
    auto* delta = motion.data() + cmd.motion_offset;
    if (batch) {
        for (unsigned i = 0; i < count; i += 6)
            record_shape(batch[i / 6], cmd.pipeline, bytes + i * stride, 6, stride, delta + i);
    } else
        record_shape(owner, cmd.pipeline, bytes, count, stride, delta);
}
void preserve_texture(Texture* image) {
    if (!recording)
        return;
    Texture* before_write = nullptr;
    for (auto& c : commands) {
        if (c.pipeline.image != image)
            continue;
        if (!before_write) {
            before_write = create_texture(image->width, image->height, image->format);
            copy_surface(image, before_write);
        }
        ++before_write->references;
        c.pipeline.image = before_write;
        gfx_release_texture(image);
    }
    if (before_write)
        gfx_release_texture(before_write);
}
} // namespace

void forget(const AnmVm* vm) {
    if (tracking.load(std::memory_order_relaxed)) {
        std::lock_guard lock(reused_lock);
        reused.push_back(vm);
    }
}
void discontinuous_move(const AnmVm* vm) {
    if (!vm || !tracking.load(std::memory_order_relaxed))
        return;
    forget(vm);
    for (auto* child = vm->child_head; child; child = child->sibling_next)
        discontinuous_move(child);
}
void begin(bool capture, bool discontinuity, bool omit_composite) {
    omit_scene_color = omit_composite;
    recording = false;
    if (!capture && !tracking.load(std::memory_order_relaxed))
        return;
    tracking.store(capture, std::memory_order_relaxed);
    clear_commands();
    {
        std::lock_guard lock(reused_lock);
        for (auto vm : reused)
            history.erase(vm);
        reused.clear();
    }
    if (discontinuity || !capture)
        history.clear();
    if (!capture) {
        clear_targets();
        return;
    }
    ++tick;
    std::erase_if(history, [](const auto& item) { return item.second.tick + 1 != tick; });
    std::erase_if(depth_copies, [](const auto& item) {
        if (item.second.tick + 1 == tick)
            return false;
        release_depth_pair(item.first, item.second);
        return true;
    });
    if (!geometry_vbo) {
        pGenBuffers(1, &geometry_vbo);
        pGenBuffers(1, &motion_vbo);
        weight_uniform = pGetUniformLocation(program, "previousWeight");
    }
    for (int i = 0; i < 3; ++i) {
        if (!base[i]) {
            const auto* source = original(i);
            base[i] = create_texture(source->width, source->height, source->format);
            work[i] = create_texture(source->width, source->height, source->format);
        }
        copy_surface(original(i), base[i]);
    }
    bind_scene();
    recording = true;
}
void end() {
    omit_scene_color = false;
    if (!recording)
        return;
    recording = false;
    if (!has_predicted_motion)
        return;
    bind_vertex_buffer(geometry_vbo);
    pBufferData(GL_ARRAY_BUFFER, geometry.size(), geometry.data(), GL_STREAM_DRAW);
    bind_vertex_buffer(motion_vbo);
    pBufferData(GL_ARRAY_BUFFER, motion.size() * sizeof(Point), motion.data(), GL_STREAM_DRAW);
}
static bool interpolate(float alpha) {
    if (commands.empty() || recording)
        return false;
    // The real draw already produced the unshifted result, including UI and masks.
    if (alpha == 0 || !has_predicted_motion) {
        blit_window(scene);
        bind_scene();
        return true;
    }
    Pipeline saved;
    saved.read();
    for (int i = 0; i < 3; ++i)
        copy_surface(base[i], work[i]);
    for (auto& [key, d] : depth_copies)
        if (d.tick == tick)
            copy_surface(base[0], work[0], d.base, d.work);
    // The Launcher predicts from the current tick by at most one logic frame.
    previous_weight = -alpha;
    for (const Command& c : commands) {
        c.pipeline.apply();
        draw_target = work_image(draw_target);
        bound_texture = work_image(bound_texture);
        if (depth_surface)
            depth_surface = depth_copies.at(depth_surface).work;
        if (c.clear_flags)
            gfx_clear_surface(c.clear_flags, c.color, c.depth);
        else {
            replaying = &c;
            gfx_draw_vertices(c.primitive, c.count, nullptr, c.stride);
            replaying = nullptr;
        }
    }
    blit_window(work[0]);
    saved.apply();
    bind_scene();
    return true;
}

void present(bool smooth, float alpha, bool drew_frame) {
    if (!(smooth && interpolate(alpha))) {
        if (!drew_frame) return;
        blit_window(scene);
    }
    gfx_present();
}
} // namespace web_presentation
#endif
void gfx_present() {
#ifdef __EMSCRIPTEN__
    if (SDL_GL_SwapWindow(platform_sdl_window()))
        EM_ASM({ Module['th18Presented']?.(); });
#else
    SDL_GL_SwapWindow(platform_sdl_window());
#endif
}
bool gfx_raster_wait() {return raster_wait;}
bool gfx_present_interval_one() {return interval_one;}
void gfx_wait_vblank() {} // SDL swap interval owns the portable presentation wait.
float gfx_render_scale() {return render_scale;}
void* gfx_native_window() {return window_handle;}

void gfx_set_render_state(GfxRenderState state,uint32_t value) {render_state[state]=value;}
void gfx_get_render_state(GfxRenderState state,uint32_t* value) {*value=render_state[state];}
void gfx_set_texture_stage(GfxTextureStage state,uint32_t value) {texture_stage[state]=value;}
void gfx_set_sampler_state(GfxSamplerState state,uint32_t value) {sampler[state]=value;}
void gfx_get_sampler_state(GfxSamplerState state,uint32_t* value) {*value=sampler[state];}
void gfx_set_transform(GfxTransform state,const GfxMatrix* value) {transforms[state]=*value;}
void gfx_get_transform(GfxTransform state,GfxMatrix* value) {*value=transforms[state];}
void gfx_set_viewport(const GfxViewport* value) {viewport=*value;}
void gfx_get_viewport(GfxViewport* value) {*value=viewport;}
void gfx_set_scissor(const GfxRect* value) {scissor=*value;}
void gfx_set_vertex_format(uint32_t value) {vertex_format=value;}
void* gfx_anm_target(int index) { return &layer_textures[index]; }
void gfx_set_texture(const void* handle) {
    auto* texture = handle == gfx_anm_target(0) ? layer_textures[0] :
                    handle == gfx_anm_target(1) ? layer_textures[1] : static_cast<Texture*>(const_cast<void*>(handle));
    if(texture)++texture->references;
    if(bound_texture)gfx_release_texture(bound_texture);
    bound_texture=texture;
}
void gfx_release_texture(void* handle) {
    if (handle == gfx_anm_target(0) || handle == gfx_anm_target(1)) return;
    auto* texture=static_cast<Texture*>(handle);
    if(--texture->references)return;
    if(texture->framebuffer) {
        pDeleteFramebuffers(1,&texture->framebuffer);
#ifdef __EMSCRIPTEN__
        if(read_framebuffer==texture->framebuffer)read_framebuffer=0;
        if(draw_framebuffer==texture->framebuffer)draw_framebuffer=0;
#endif
    }
#ifdef __EMSCRIPTEN__
    if (active_texture == texture->id) active_texture=0;
#endif
    glDeleteTextures(1,&texture->id);delete texture;
}
void* gfx_create_depth_surface(uint32_t width,uint32_t height) {
    auto* depth=new Depth;
#ifdef __EMSCRIPTEN__
    depth->serial=next_depth_serial++;
#endif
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

void gfx_clear_surface(uint32_t flags,uint32_t color,float depth) {
#ifdef __EMSCRIPTEN__
    if (web_presentation::omit_scene_color && draw_target == scene) {
        flags &= ~GfxClearColor;
        if (!flags) return;
    }
    if(web_presentation::recording) {
        auto& c=web_presentation::record_state();
        c.clear_flags=flags;c.color=color;c.depth=depth;
    }
#endif
    bind_scene();set_scissor_test(true);
    GfxRect area{int32_t(viewport.X),int32_t(viewport.Y),int32_t(viewport.X+viewport.Width),int32_t(viewport.Y+viewport.Height)};
    if(render_state[GfxScissor]) {
        area.left=std::max(area.left,scissor.left);area.top=std::max(area.top,scissor.top);
        area.right=std::min(area.right,scissor.right);area.bottom=std::min(area.bottom,scissor.bottom);
    }
    set_scissor_box(area);
    set_depth_write(true);
#ifdef __EMSCRIPTEN__
    glClearDepthf(depth);
#else
    glClearDepth(depth);
#endif
    glClearColor(float(color>>16&255)/255,float(color>>8&255)/255,float(color&255)/255,float(color>>24)/255);
    glClear((flags&GfxClearColor?GL_COLOR_BUFFER_BIT:0)|(flags&GfxClearDepth?GL_DEPTH_BUFFER_BIT:0));
}

void gfx_clear_area(const GfxRect& area, uint32_t flags, uint32_t color) {
    auto previous = viewport;
    viewport = {uint32_t(area.left), uint32_t(area.top), uint32_t(area.right - area.left),
                uint32_t(area.bottom - area.top), 0, 1};
    gfx_clear_surface(flags, color, 1);
    viewport = previous;
}

void gfx_draw_vertices(GfxPrimitive type,uint32_t count,const void* data,uint32_t stride) {
#ifdef __EMSCRIPTEN__
    if (web_presentation::omit_scene_color && draw_target == scene &&
        !(depth_surface && render_state[GfxDepthTest] && render_state[GfxDepthWrite])) return;
#endif
    const uint32_t vertex_count=type==GfxTriangles?count*3:type==GfxLineStrip?count+1:count+2;
#ifdef __EMSCRIPTEN__
    if(web_presentation::recording)web_presentation::record_draw(type,count,data,stride,vertex_count);
#endif
    bind_scene();
    apply_raster_state();
    bind_texture(bound_texture?bound_texture->id:0);
    if(bound_texture)apply_sampling(*bound_texture);
#ifndef __EMSCRIPTEN__
    pUseProgram(program);
#endif
    const bool screen=(vertex_format&GfxPositionMask)==GfxScreenPosition;
    const bool transform_uv=texture_stage[GfxTextureTransform]==GfxTextureCoordinates2;
    // Screen-space vertices bypass both matrix paths in the vertex shader.
    if (!screen) {
        matrix_uniform(World,transforms[GfxWorld]);
        matrix_uniform(View,transforms[GfxView]);
        matrix_uniform(Projection,transforms[GfxProjection]);
        if (transform_uv) matrix_uniform(TextureMatrix,transforms[GfxTextureMatrix]);
    }
    viewport_uniform();
    integer_uniform(Transformed,screen);
    integer_uniform(TextureTransform,transform_uv);
    integer_uniform(FogEnabled,render_state[GfxFog]!=0);
    integer_uniform(FogRange,render_state[GfxRangeFog]!=0);
    if(uniform_changed(FogStart,render_state[GfxFogStart]))pUniform1f(uniforms[FogStart],as_float(render_state[GfxFogStart]));
    if(uniform_changed(FogEnd,render_state[GfxFogEnd]))pUniform1f(uniforms[FogEnd],as_float(render_state[GfxFogEnd]));
    color_uniform(FogColor,render_state[GfxFogColor]);color_uniform(Factor,render_state[GfxTextureFactor]);
    integer_uniform(HasTexture,bound_texture!=nullptr);
    integer_uniform(ColorOp,texture_stage[GfxColorOperation]);
    integer_uniform(ColorArg1,texture_stage[GfxColorArgument1]);
    integer_uniform(ColorArg2,texture_stage[GfxColorArgument2]);
    integer_uniform(AlphaOp,texture_stage[GfxAlphaOperation]);
    integer_uniform(AlphaArg1,texture_stage[GfxAlphaArgument1]);
    integer_uniform(AlphaArg2,texture_stage[GfxAlphaArgument2]);
    integer_uniform(AlphaTest,render_state[GfxAlphaTest]!=0);
#ifdef __EMSCRIPTEN__
    draw_uniforms.initialized=true;
#endif
    const GLenum topologies[]={0,GL_POINTS,GL_LINES,GL_LINE_STRIP,GL_TRIANGLES,GL_TRIANGLE_STRIP,GL_TRIANGLE_FAN};
    uintptr_t base=0;
#ifndef __EMSCRIPTEN__
    pBindVertexArray(vertex_array);
#endif
#ifdef __EMSCRIPTEN__
    set_vertex_attribute(3,web_presentation::replaying!=nullptr);
    if(const auto* cmd=web_presentation::replaying) {
        stream_stride=0;
        bind_vertex_buffer(web_presentation::motion_vbo);
        pVertexAttribPointer(3,2,GL_FLOAT,GL_FALSE,0,reinterpret_cast<void*>(cmd->motion_offset*sizeof(web_presentation::Point)));
        pUniform1f(web_presentation::weight_uniform,web_presentation::previous_weight);
        bind_vertex_buffer(web_presentation::geometry_vbo);
        base=cmd->data_offset;
    } else
#endif
    {
        bind_vertex_buffer(vertices);
        // The ANM world-sprite buffer stores XYZ and UV. Color and matrices
        // change between draws without changing these four vertices.
        const bool world_quad=vertex_format==(GfxPosition|GfxTextureCoordinates) &&
            vertex_count==4 && stride==5*sizeof(float);
        if(!world_quad || !stream_has_world_quad || std::memcmp(data,last_world_quad,sizeof(last_world_quad))) {
            pBufferData(GL_ARRAY_BUFFER,vertex_count*stride,data,GL_STREAM_DRAW);
            if(world_quad)std::memcpy(last_world_quad,data,sizeof(last_world_quad));
        }
        stream_has_world_quad=world_quad;
#ifdef __EMSCRIPTEN__
        // Replacing the stream buffer's storage preserves its VAO pointers.
        if (stream_stride == stride && stream_format == vertex_format) {
            glDrawArrays(topologies[type],0,vertex_count);
            return;
        }
        stream_stride=stride;
        stream_format=vertex_format;
#endif
    }
    set_vertex_attribute(0,true);
    pVertexAttribPointer(0,screen?4:3,GL_FLOAT,GL_FALSE,stride,reinterpret_cast<void*>(base));
    uintptr_t offset=base+(screen?16:12);
    const bool has_color=(vertex_format&GfxVertexColor)!=0;
    set_vertex_attribute(1,has_color);
    if(has_color) {
        pVertexAttribPointer(1,4,GL_UNSIGNED_BYTE,GL_TRUE,stride,reinterpret_cast<void*>(offset));offset+=4;
    }
    const bool has_uv=(vertex_format&GfxTextureCoordinates)!=0;
    set_vertex_attribute(2,has_uv);
    if(has_uv)
        pVertexAttribPointer(2,2,GL_FLOAT,GL_FALSE,stride,reinterpret_cast<void*>(offset));
    glDrawArrays(topologies[type],0,vertex_count);
}

int32_t gfx_read_scene(uint32_t* pixels,uint32_t& width,uint32_t& height) {
    width=scene->width;height=scene->height;
    bind_framebuffer(GL_READ_FRAMEBUFFER,framebuffer(scene));
    read_pixels(0,0,width,height,pixels);
    return 0;
}

void gfx_copy_scene_texture(void* handle,const GfxRect& destination,const GfxRect& source,bool opaque) {
    auto* texture=static_cast<Texture*>(handle);
#ifdef __EMSCRIPTEN__
    web_presentation::preserve_texture(texture);
#endif
    const int source_width=source.right-source.left,source_height=source.bottom-source.top;
    const int width=destination.right-destination.left,height=destination.bottom-destination.top;
    std::vector<uint32_t> input(size_t(source_width)*source_height),output(size_t(width)*height);
    bind_framebuffer(GL_READ_FRAMEBUFFER,framebuffer(opaque && gfx_game_surfaces_prepared() ? layer_textures[1] : scene));
    read_pixels(source.left,source.top,source_width,source_height,input.data());
    for(int y=0;y<height;++y)for(int x=0;x<width;++x) {
        // D3DX_FILTER_POINT maps the destination's integer coordinate; GL's
        // blit uses pixel centres and selects different texels when scaling.
        uint32_t pixel=input[size_t(y*source_height/height)*source_width+x*source_width/width];
        if(opaque)pixel|=0xff000000u;
        if(texture->format==GfxArgb4444)pixel=((pixel>>4)&0x0f0f0f0f)*17u;
        output[size_t(y)*width+x]=pixel;
    }
    bind_texture(texture->id);
    write_pixels(texture->format,destination.left,destination.top,width,height,output.data());
    bind_scene();
}
void gfx_set_layer_target(int index) {
    anm_flush_batch();
    gfx_set_texture(nullptr);
    draw_target = index < 0 ? scene : layer_textures[index];
    bind_scene();
    viewport = {0, 0, uint32_t(scene->width), uint32_t(scene->height), 0, 1};
    scissor = {0, 0, scene->width, scene->height};
}

namespace {
struct PixelLayout {GfxPixelFormat format;int bytes;};
const PixelLayout layouts[]={{GfxUnknownFormat,0},{GfxArgb8888,4},{GfxUnknownFormat,0},
    {GfxRgb565,2},{GfxUnknownFormat,0},{GfxArgb4444,2},{GfxUnknownFormat,0},{GfxGray8,1}};

uint32_t unpack_pixel(const uint8_t* input,GfxPixelFormat format) {
    if(format==GfxArgb8888) {uint32_t value;std::memcpy(&value,input,4);return value;}
    if(format==GfxGray8)return 0xff000000u|uint32_t(*input)*0x010101u;
    uint16_t value;std::memcpy(&value,input,2);
    if(format==GfxArgb4444)
        return ((uint32_t(value>>12)<<24)|((value>>8&15)<<16)|((value>>4&15)<<8)|(value&15))*17u;
    const uint32_t r=value>>11,g=value>>5&63,b=value&31;
    return 0xff000000u|((r<<3|r>>2)<<16)|((g<<2|g>>4)<<8)|(b<<3|b>>2);
}
void pack_pixel(uint8_t* output,GfxPixelFormat format,uint32_t value) {
    if(format==GfxArgb8888) {std::memcpy(output,&value,4);return;}
    if(format==GfxGray8){*output=uint8_t(value>>16);return;}
    const uint16_t packed=format==GfxArgb4444?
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

std::vector<uint8_t> crop_image(const uint8_t* input,int source_width,
                               const GfxRect& source,int width,int height,PixelLayout layout,bool triangle) {
    std::vector<uint8_t> output(size_t(width)*height*layout.bytes);
    const int source_w=source.right-source.left,source_h=source.bottom-source.top;
    if(!triangle) {
        // D3DX_FILTER_NONE copies without rescaling and clears the unused area.
        for(int y=0;y<std::min(height,source_h);++y)
            std::memcpy(output.data()+size_t(y)*width*layout.bytes,
                input+(size_t(y+source.top)*source_width+source.left)*layout.bytes,
                size_t(std::min(width,source_w))*layout.bytes);
        return output;
    }
    auto horizontal=triangle_weights(source_w,width),vertical=triangle_weights(source_h,height);
    std::vector<float> accumulated(size_t(width)*height*4);
    const int masks[4]={layout.format==GfxRgb565?31:layout.format==GfxArgb4444?15:255,
        layout.format==GfxRgb565?63:layout.format==GfxArgb4444?15:255,
        layout.format==GfxRgb565?31:layout.format==GfxArgb4444?15:255,
        layout.format==GfxArgb4444?15:255};
    for(int sy=0;sy<source_h;++sy)for(int sx=0;sx<source_w;++sx) {
        const uint8_t* input_pixel=input+(size_t(sy+source.top)*source_width+sx+source.left)*layout.bytes;
        uint32_t packed=0;std::memcpy(&packed,input_pixel,layout.bytes);
        float channels[4];
        for(int c=0;c<4;++c) {
            const int shift=layout.format==GfxArgb4444?c*4:
                layout.format==GfxRgb565?(c==0?0:c==1?5:11):c*8;
            const int level=(layout.format==GfxRgb565||layout.format==GfxGray8)&&c==3?255:
                layout.format==GfxGray8?packed&255:(packed>>shift)&masks[c];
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
            const int32_t x=int16_t(header.x),y=int16_t(header.y);
            const GfxRect source_rect{x,y,std::min<int32_t>(source_width,x+header.width),std::min<int32_t>(source_height,y+header.height)};
            pixels=crop_image(source.data(),source_width,source_rect,width,height,layout,low_res);
        } else pixels=std::move(source);
        gfx_fill_transparent_rgb(pixels.data(),width,height,width*layout.bytes,layout.format);
    } else {
        const auto* thtx = reinterpret_cast<const AnmThxHeader*>(segment.thtx);
        const bool shrink = thtx && header.low_res_scale && render_scale < 2.0f;
        const auto size = [=](int length) { return shrink ? int(length * render_scale * 0.5f) : length; };
        width = size(header.width);
        height = size(header.height);
        pixels.resize(size_t(width) * height * layout.bytes);
        if (thtx) {
            const uint8_t* source = thtx->data;
            std::vector<uint8_t> reduced;
            const int tile_width = size(thtx->width), tile_height = size(thtx->height);
            if (shrink) {
                // TH18 4864d4: D3DX_FILTER_TRIANGLE | MIRROR_U | MIRROR_V.
                const GfxRect area{0, 0, thtx->width, thtx->height};
                reduced = crop_image(source, thtx->width, area, tile_width, tile_height, layout, true);
                source = reduced.data();
            }
            const size_t row_bytes = size_t(tile_width) * layout.bytes;
            for (int y = 0; y < tile_height; ++y)
                std::memcpy(pixels.data() + size_t(y) * width * layout.bytes, source + y * row_bytes, row_bytes);
        }
    }
    auto expanded=expand_pixels(pixels.data(),width,height,layout);
    handle=create_texture(width,height,layout.format,expanded.data());
    return 0;
}

void gfx_load_texture_image(void* handle,const void* data,size_t size) {
    auto* texture=static_cast<Texture*>(handle);
#ifdef __EMSCRIPTEN__
    web_presentation::preserve_texture(texture);
#endif
    const PixelLayout layout{texture->format,texture->format==GfxArgb8888?4:texture->format==GfxGray8?1:2};
    int width,height;auto pixels=decode_image(data,size,layout,width,height);
    const GfxRect source{0,0,width,height};
    pixels=crop_image(pixels.data(),width,source,texture->width,texture->height,layout,false);
    gfx_fill_transparent_rgb(pixels.data(),texture->width,texture->height,texture->width*layout.bytes,layout.format);
    auto expanded=expand_pixels(pixels.data(),texture->width,texture->height,layout);
    bind_texture(texture->id);
    write_pixels(texture->format,0,0,texture->width,texture->height,expanded.data());
}
void gfx_clear_texture(void* handle) {
    auto* texture=static_cast<Texture*>(handle);
#ifdef __EMSCRIPTEN__
    web_presentation::preserve_texture(texture);
#endif
    std::vector<uint32_t> zeros(size_t(texture->width)*texture->height,0u);
    bind_texture(texture->id);
    write_pixels(texture->format,0,0,texture->width,texture->height,zeros.data());
}
void gfx_texture_size(const void* handle,uint32_t& width,uint32_t& height) {
    const auto* texture=static_cast<const Texture*>(handle);width=texture->width;height=texture->height;
}
void* gfx_create_text_texture(int width,int height) {return create_texture(width,height,GfxArgb4444);}
void gfx_write_text_texture(const void* handle,const float* uv,const uint16_t* pixels,int stride) {
    const auto* texture=static_cast<const Texture*>(handle);
#ifdef __EMSCRIPTEN__
    web_presentation::preserve_texture(const_cast<Texture*>(texture));
#endif
    const int x=int(uv[0]*texture->width),y=int(uv[1]*texture->height);
    const int width=int(uv[6]*texture->width)-x,height=int(uv[7]*texture->height)-y;
    std::vector<uint32_t> expanded(size_t(width)*height);
    for(int row=0;row<height;++row)for(int column=0;column<width;++column)
        expanded[size_t(row)*width+column]=unpack_pixel(reinterpret_cast<const uint8_t*>(pixels+row*stride+column),GfxArgb4444);
    bind_texture(texture->id);
    write_pixels(texture->format,x,y,width,height,expanded.data());
}
