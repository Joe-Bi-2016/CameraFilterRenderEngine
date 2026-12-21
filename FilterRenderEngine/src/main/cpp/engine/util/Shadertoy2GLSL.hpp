#ifndef __Shadertoy2GLSL_h__
#define __Shadertoy2GLSL_h__
// Shadertoy GLSL → Standard OpenGL ES 3.00 GLSL Converter
// Usage: char* glsl = shadertoy2GLSL(src); ... freeStandardGLSL(glsl);

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <stdbool.h>

// ===================== Basic Tools =====================

static bool is_ident_char(char c) {
    return isalnum((unsigned char)c) || c == '_';
}

static char* my_strdup(const char* s) {
    if (!s) return NULL;
    size_t n = strlen(s) + 1;
    char* p = (char*)malloc(n);
    if (p) memcpy(p, s, n);
    return p;
}

typedef struct { 
    char* data; 
    size_t len, cap; 
} StrBuf;

static void sb_init(StrBuf* sb, size_t cap) {
    if (cap < 16) cap = 16;
    sb->data = (char*)malloc(cap);
    sb->len = 0; 
    sb->cap = cap;
    if (sb->data) sb->data[0] = '\0';
}

static void sb_ensure(StrBuf* sb, size_t extra) {
    if (sb->len + extra + 1 > sb->cap) {
        size_t nc = sb->cap ? sb->cap : 64;
        while (nc < sb->len + extra + 1) 
            nc *= 2;
        char* nd = (char*)realloc(sb->data, nc);
        if (!nd) return;
        sb->data = nd; 
        sb->cap = nc;
    }
}

static void sb_append_n(StrBuf* sb, const char* s, size_t n) {
    sb_ensure(sb, n);
    if (!sb->data) return;
    memcpy(sb->data + sb->len, s, n);
    sb->len += n;
    sb->data[sb->len] = '\0';
}

static void sb_append(StrBuf* sb, const char* s) {
    if (!s) return;
    sb_append_n(sb, s, strlen(s));
}

static void sb_append_char(StrBuf* sb, char c) { sb_append_n(sb, &c, 1); }

static void sb_free(StrBuf* sb) { free(sb->data); sb->data = NULL; sb->len = sb->cap = 0; }

// ===================================== Warning Collection =====================================

#define MAX_WARNINGS 32

typedef struct { 
    char* items[MAX_WARNINGS]; 
    int count; 
} Warnings;

static void warn_add(Warnings* w, const char* msg) {
    if (w && w->count < MAX_WARNINGS) 
        w->items[w->count++] = my_strdup(msg);
}

static void warn_print(Warnings* w) {
    for (int i = 0; i < w->count; ++i)
        printf("%s\n", w->items[i]);
}

static void warn_free(Warnings* w) {
    for (int i = 0; i < w->count; i++) 
        free(w->items[i]);
    w->count = 0;
}

// ===================================== Stage 1: Analyze =====================================
// Find standalone identifiers in the source code, skip comments and strings

static bool has_identifier(const char* src, const char* word) {
    size_t wlen = strlen(word);
    const char* p = src;
    while (*p) {
        if (p[0] == '/' && p[1] == '/') { 
            while (*p && *p != '\n')
                p++; 
            continue; 
        }
        if (p[0] == '/' && p[1] == '*') {
            p += 2; 
            while (*p && !(p[0] == '*' && p[1] == '/'))
                p++;
            if (*p) 
                p += 2; 
            continue;
        }
        if (*p == '"') {
            p++; 
            while (*p && *p != '"') { 
                if (*p == '\\' && p[1]) 
                    p++; 
                p++;
            }
            if (*p) 
                p++; 
            continue;
        }
        if (isalpha((unsigned char)*p) || *p == '_') {
            const char* start = p;
            while (is_ident_char(*p)) 
                p++;
            if ((size_t)(p - start) == wlen && strncmp(start, word, wlen) == 0)
                return true;
            continue;
        }
        p++;
    }
    return false;
}

typedef struct {
    bool iTime, iResolution, iMouse, iFrame, iTimeDelta, iFrameRate;
    bool iDate, iSampleRate;
    bool iChannel0, iChannel1, iChannel2, iChannel3;
    bool iChannelResolution, iChannelTime;
} UsedUniforms;

static void analyze_uniforms(const char* src, UsedUniforms* u) {
    memset(u, 0, sizeof(*u));
    u->iTime = has_identifier(src, "iTime");
    u->iResolution = has_identifier(src, "iResolution");
    u->iMouse = has_identifier(src, "iMouse");
    u->iFrame = has_identifier(src, "iFrame");
    u->iTimeDelta = has_identifier(src, "iTimeDelta");
    u->iFrameRate = has_identifier(src, "iFrameRate");
    u->iDate = has_identifier(src, "iDate");
    u->iSampleRate = has_identifier(src, "iSampleRate");
    u->iChannel0 = has_identifier(src, "iChannel0");
    u->iChannel1 = has_identifier(src, "iChannel1");
    u->iChannel2 = has_identifier(src, "iChannel2");
    u->iChannel3 = has_identifier(src, "iChannel3");
    u->iChannelResolution = has_identifier(src, "iChannelResolution");
    u->iChannelTime = has_identifier(src, "iChannelTime");
}

// ===================================== Stage 2: Adapt =====================================
// Old-style function names → ES 3.00 function names (sorted by length in descending order, making sure longer names match first)

static const struct { 
    const char* from;
    const char* to; 
} g_func_map[] = {
    {"texture2DProjLodEXT", "textureProjLod"},
    {"texture2DProjLod",    "textureProjLod"},
    {"texture2DLodEXT",     "textureLod"},
    {"texture2DLod",        "textureLod"},
    {"texture2DProj",       "textureProj"},
    {"texture2D",           "texture"},
    {"textureCubeLodEXT",   "textureLod"},
    {"textureCubeLod",      "textureLod"},
    {"textureCube",         "texture"},
};
static const size_t g_func_map_count = sizeof(g_func_map) / sizeof(g_func_map[0]);

static void adapt_body(StrBuf* out, const char* src, Warnings* w) {
    const char* p = src;
    bool in_define = false;
    bool first_ident_in_define = false;

    while (*p) {
        // line start detection: the first identifier (macro name) in a #define line is not replaced
        if (p == src || p[-1] == '\n') {
            in_define = false;
            first_ident_in_define = false;
            const char* q = p;
            while (*q == ' ' || *q == '\t') 
                q++;
            if (strncmp(q, "#define", 7) == 0) {
                in_define = true;
                first_ident_in_define = true;
            }
        }

        // copy the notes as is
        if (p[0] == '/' && p[1] == '/') {
            const char* s = p; 
            while (*p && *p != '\n')
                p++;
            sb_append_n(out, s, p - s);
            continue;
        }
        if (p[0] == '/' && p[1] == '*') {
            const char* s = p; 
            p += 2;
            while (*p && !(p[0] == '*' && p[1] == '/'))
                p++;
            if (*p) p += 2;
            sb_append_n(out, s, p - s);
            continue;
        }
        // copy the string as is
        if (*p == '"') {
            const char* s = p;
            p++;
            while (*p && *p != '"') { 
                if (*p == '\\' && p[1]) 
                    p += 2;
                else
                    p++; 
            }
            if (*p)
                p++;
            sb_append_n(out, s, p - s); 
            continue;
        }

        // identifier
        if (isalpha((unsigned char)*p) || *p == '_') {
            const char* start = p;
            while (is_ident_char(*p)) 
                p++;
            size_t len = (size_t)(p - start);

            // #define Macro name unchanged
            if (in_define && first_ident_in_define) {
                sb_append_n(out, start, len);
                first_ident_in_define = false;
                continue;
            }

            // function name mapping
            bool replaced = false;
            for (size_t i = 0; i < g_func_map_count; i++) {
                if (len == strlen(g_func_map[i].from) &&
                    strncmp(start, g_func_map[i].from, len) == 0) {
                    sb_append(out, g_func_map[i].to);
                    replaced = true; 
                    break;
                }
            }
            if (replaced) 
                continue;

            // gl_FragColor → fragColor
            if (len == 12 && strncmp(start, "gl_FragColor", 12) == 0) {
                sb_append(out, "fragColor");
                warn_add(w, "gl_FragColor replaced with fragColor");
                continue;
            }

            // saturate(x) → clamp(x, 0.0, 1.0) (parentheses matching, supports nesting)
            if (len == 8 && strncmp(start, "saturate", 8) == 0) {
                const char* q = p;
                while (*q == ' ' || *q == '\t' || *q == '\n' || *q == '\r') 
                    q++;
                if (*q == '(') {
                    const char* paren = q;
                    int depth = 0;
                    const char* r = paren;
                    while (*r) {
                        if (*r == '(') 
                            depth++;
                        else if (*r == ')') { 
                            depth--; 
                            if (depth == 0) 
                                break;
                        }
                        r++;
                    }
                    if (*r == ')') {
                        size_t arglen = (size_t)(r - paren - 1);
                        char* arg = (char*)malloc(arglen + 1);
                        if (arg) {
                            memcpy(arg, paren + 1, arglen);
                            arg[arglen] = '\0';
                            StrBuf adapted;
                            sb_init(&adapted, arglen + 32);
                            adapt_body(&adapted, arg, w);  // recursively adapt parameters
                            free(arg);
                            sb_append(out, "clamp(");
                            sb_append(out, adapted.data ? adapted.data : "0.0");
                            sb_append(out, ", 0.0, 1.0)");
                            sb_free(&adapted);
                        }
                        else {
                            sb_append(out, "clamp(0.0, 0.0, 1.0)");
                        }
                        p = r + 1;
                        continue;
                    }
                }
                sb_append_n(out, start, len);
                continue;
            }

            sb_append_n(out, start, len);
            continue;
        }

        // numeric literal: remove the f/F suffix
        if (isdigit((unsigned char)*p) || (*p == '.' && isdigit((unsigned char)p[1]))) {
            const char* start = p;
            // skip hexadecimal integers directly
            if (*p == '0' && (p[1] == 'x' || p[1] == 'X')) {
                p += 2; 
                while (isxdigit((unsigned char)*p))
                    p++;
                sb_append_n(out, start, (size_t)(p - start)); 
                continue;
            }
            while (isdigit((unsigned char)*p))
                p++;
            if (*p == '.') { 
                p++; 
                while (isdigit((unsigned char)*p))
                    p++;
            }
            if (*p == 'e' || *p == 'E') {
                const char* es = p; 
                p++;
                if (*p == '+' || *p == '-') 
                    p++;
                if (isdigit((unsigned char)*p)) { 
                    while (isdigit((unsigned char)*p))
                        p++; 
                }
                else 
                    p = es;
            }
            if (*p == 'f' || *p == 'F') {
                if (!is_ident_char(p[1])) {  // make sure it's not part of an identifier
                    sb_append_n(out, start, (size_t)(p - start));
                    p++; 
                    continue;
                }
            }
            sb_append_n(out, start, (size_t)(p - start));
            continue;
        }

        if (*p == '\n') { 
            in_define = false; 
            first_ident_in_define = false; 
        }
        sb_append_char(out, *p);
        p++;
    }
}

// ===================================== Stage 3: Filter =====================================
// Stripping #version / #extension / precision declarations from user code

static void filter_user_code(StrBuf* out, const char* src, Warnings* w) {
    const char* p = src;
    while (*p) {
        const char* q = p;
        while (*q == ' ' || *q == '\t')
            q++;

        if (*q == '#') {
            if (strncmp(q, "#version", 8) == 0) {
                while (*p && *p != '\n')
                    p++;
                if (*p == '\n') 
                    p++;
                continue;
            }
            if (strncmp(q, "#extension", 10) == 0) {
                while (*p && *p != '\n')
                    p++;
                if (*p == '\n')
                    p++;
                warn_add(w, "#extension directive stripped (ES 3.00 built-ins assumed)");
                continue;
            }
        }
        // leading precision declaration (local precision inside functions is not handled)
        if (strncmp(q, "precision", 9) == 0 && !is_ident_char(q[9])) {
            while (*p && *p != ';' && *p != '\n') 
                p++;
            if (*p == ';') 
                p++;
            continue;
        }

        while (*p && *p != '\n') { 
            sb_append_char(out, *p); 
            p++; 
        }
        if (*p == '\n') { 
            sb_append_char(out, '\n');
            p++; 
        }
    }
}

// ===================================== Stage 4: Emit Header =====================================

typedef struct {
    const char* precision;  // "highp" / "mediump" / "lowp"
    bool flipY;             // flip Y or not (for backends like Vulkan that use top-left origin)
} ConvertOptions;

static void emit_header(StrBuf* out, const UsedUniforms* u, const ConvertOptions* opt) {
    sb_append(out, "#version 300 es\n");
    sb_append(out, "precision ");
    sb_append(out, (opt && opt->precision) ? opt->precision : "highp");
    sb_append(out, " float;\n");
    sb_append(out, "precision highp int;\n\n");

    sb_append(out, "// --- Shadertoy-compatible uniforms ---\n");
    if (u->iResolution)      sb_append(out, "uniform vec2  iResolution;\n");
    if (u->iTime)            sb_append(out, "uniform float iTime;\n");
    if (u->iTimeDelta)       sb_append(out, "uniform float iTimeDelta;\n");
    if (u->iFrame)           sb_append(out, "uniform int   iFrame;\n");
    if (u->iFrameRate)       sb_append(out, "uniform float iFrameRate;\n");
    if (u->iMouse)           sb_append(out, "uniform vec4  iMouse;\n");
    if (u->iDate)            sb_append(out, "uniform vec4  iDate;\n");
    if (u->iSampleRate)      sb_append(out, "uniform float iSampleRate;\n");
    if (u->iChannel0)        sb_append(out, "uniform sampler2D iChannel0;\n");
    if (u->iChannel1)        sb_append(out, "uniform sampler2D iChannel1;\n");
    if (u->iChannel2)        sb_append(out, "uniform sampler2D iChannel2;\n");
    if (u->iChannel3)        sb_append(out, "uniform sampler2D iChannel3;\n");
    if (u->iChannelResolution) sb_append(out, "uniform vec3  iChannelResolution[4];\n");
    if (u->iChannelTime)     sb_append(out, "uniform float iChannelTime[4];\n");

    // flipY need iResolution
    if (opt && opt->flipY && !u->iResolution)
        sb_append(out, "uniform vec3  iResolution;\n");

    sb_append(out, "\n");
}

// ===================================== Stage 5: Assemble =====================================

char* getStandardGLSLEx(const char* shadertoy, const ConvertOptions* opt) {
    if (!shadertoy) 
        return NULL;

    ConvertOptions def = { "highp", false };
    if (!opt) opt = &def;

    Warnings w; 
    memset(&w, 0, sizeof(w));

    // 1. analyze
    UsedUniforms u;
    analyze_uniforms(shadertoy, &u);

    // 2. adapt
    StrBuf adapted;
    sb_init(&adapted, strlen(shadertoy) * 2 + 256);
    adapt_body(&adapted, shadertoy, &w);

    // 3. filter
    StrBuf filtered;
    sb_init(&filtered, (adapted.len ? adapted.len : 256) + 256);
    filter_user_code(&filtered, adapted.data ? adapted.data : "", &w);

    // 4. emit header
    StrBuf header;
    sb_init(&header, 512);
    emit_header(&header, &u, opt);

    // 5. assemble
    StrBuf result;
    sb_init(&result, header.len + filtered.len + 512);
    sb_append(&result, header.data);
    sb_append(&result, "out vec4 fragColor;\n\n");

    if (w.count > 0) {
        for (int i = 0; i < w.count; i++) {
            sb_append(&result, "// WARNING: ");
            sb_append(&result, w.items[i]);
            sb_append(&result, "\n");
        }
        sb_append(&result, "\n");
    }

    sb_append(&result, "// --- User shader code ---\n");
    sb_append(&result, filtered.data ? filtered.data : "");
    sb_append(&result, "\n\n");

    sb_append(&result, "// --- Standard entry point ---\n");
    sb_append(&result, "void main() {\n");
    if (opt->flipY) {
        sb_append(&result, "    vec2 coord = gl_FragCoord.xy;\n");
        sb_append(&result, "    coord.y = iResolution.y - coord.y;\n");
        sb_append(&result, "    mainImage(fragColor, coord);\n");
    }
    else {
        sb_append(&result, "    mainImage(fragColor, gl_FragCoord.xy);\n");
    }
    sb_append(&result, "}\n");

    sb_free(&adapted);
    sb_free(&filtered);
    sb_free(&header);

    warn_print(&w);
    warn_free(&w);
	
    // Note: caller is responsible for free()
    return result.data;
}

// ===================================== Call API =====================================

char* shadertoy2GLSL(const char* shadertoy) {
    return getStandardGLSLEx(shadertoy, NULL);
}

void  freeStandardGLSL(char* glsl) {
    if (glsl) free(glsl);
}

#endif // __Shadertoy2GLSL_h__
