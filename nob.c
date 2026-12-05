#define _CRT_SECURE_NO_WARNINGS
#define NOB_IMPLEMENTATION
#define NOB_STRIP_PREFIX
#include "nob.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum {
    TARGET_NATIVE = 0,
    TARGET_WINDOWS,
    TARGET_LINUX,
    TARGET_ARM_GLIBC
} TargetKind;

typedef struct {
    TargetKind target;
    const char *cc_override;
    const char *out_override;
    const char *sysroot;
    const char *arm_libs;

    bool src_yandex;
    bool src_smtc;
    bool src_mpris;

    bool cli_lastfm;
    bool cli_listenbrainz;
    bool cli_tealfm;
} BuildSpec;

static void print_usage(const char *argv0) {
    printf(
        "microscrobbler build system\n\n"
        "Usage:\n"
        "  %s <preset>\n"
        "  %s [--target=<target>] [--source=<source>] [--client=<c1,c2,...>] [--cc=<path>] [--out=<path>]\n\n"
        "Targets:\n"
        "  native            Host OS default (windows on Windows, linux on Linux)\n"
        "  windows           Windows x64 (WinHTTP, MSVC cl.exe or clang/gcc)\n"
        "  linux             Linux native (OpenSSL, cc/gcc/clang)\n"
        "  arm-glibc         ARM-32 armv7-linux-gnueabihf GLIBC 2.4+ (Yandex Station Mini)\n\n"
        "Sources (choose one):\n"
        "  yandex            Yandex Station maind.log tailer + Yandex Music API\n"
        "  smtc              Windows System Media Transport Controls (Windows only)\n"
        "  mpris             Linux MPRIS2 over D-Bus (Linux only)\n\n"
        "Clients (comma-separated, one or more):\n"
        "  lastfm            Last.fm API 2.0\n"
        "  listenbrainz      ListenBrainz API v1\n"
        "  tealfm            teal.fm (ATProto)\n\n"
        "Presets:\n"
        "  yastation         --target=arm-glibc --source=yandex --client=lastfm\n"
        "  yastation-all     --target=arm-glibc --source=yandex --client=lastfm,listenbrainz,tealfm\n"
        "  win-smtc-tealfm   --target=windows   --source=smtc   --client=tealfm\n"
        "  win-smtc-lastfm   --target=windows   --source=smtc   --client=lastfm\n"
        "  win-smtc-all      --target=windows   --source=smtc   --client=lastfm,listenbrainz,tealfm\n"
        "  linux-mpris-all   --target=linux     --source=mpris  --client=lastfm,listenbrainz,tealfm\n",
        argv0, argv0);
}

static bool parse_source(BuildSpec *s, const char *val) {
    if (strcmp(val, "yandex") == 0) {
        s->src_yandex = true;
        return true;
    }
    if (strcmp(val, "smtc") == 0) {
        s->src_smtc = true;
        return true;
    }
    if (strcmp(val, "mpris") == 0) {
        s->src_mpris = true;
        return true;
    }
    nob_log(NOB_ERROR, "Unknown source '%s' (expected: yandex, smtc, mpris)", val);
    return false;
}

static bool parse_clients(BuildSpec *s, const char *csv) {
    char buf[256];
    char *p;
    char *tok;

    snprintf(buf, sizeof(buf), "%s", csv);
    p = buf;
    while ((tok = p) != NULL) {
        char *comma = strchr(p, ',');
        if (comma) {
            *comma = 0;
            p = comma + 1;
        } else {
            p = NULL;
        }
        if (!*tok) {
            continue;
        }
        if (strcmp(tok, "lastfm") == 0) {
            s->cli_lastfm = true;
        } else if (strcmp(tok, "listenbrainz") == 0) {
            s->cli_listenbrainz = true;
        } else if (strcmp(tok, "tealfm") == 0) {
            s->cli_tealfm = true;
        } else if (strcmp(tok, "all") == 0) {
            s->cli_lastfm = true;
            s->cli_listenbrainz = true;
            s->cli_tealfm = true;
        } else {
            nob_log(NOB_ERROR, "Unknown client '%s' (expected: lastfm, listenbrainz, tealfm, all)", tok);
            return false;
        }
    }
    return true;
}

static bool apply_preset(BuildSpec *s, const char *name) {
    if (strcmp(name, "yastation") == 0) {
        s->target = TARGET_ARM_GLIBC;
        s->src_yandex = true;
        s->cli_lastfm = true;
        return true;
    }
    if (strcmp(name, "yastation-all") == 0) {
        s->target = TARGET_ARM_GLIBC;
        s->src_yandex = true;
        s->cli_lastfm = true;
        s->cli_listenbrainz = true;
        s->cli_tealfm = true;
        return true;
    }
    if (strcmp(name, "win-smtc-tealfm") == 0) {
        s->target = TARGET_WINDOWS;
        s->src_smtc = true;
        s->cli_tealfm = true;
        return true;
    }
    if (strcmp(name, "win-smtc-lastfm") == 0) {
        s->target = TARGET_WINDOWS;
        s->src_smtc = true;
        s->cli_lastfm = true;
        return true;
    }
    if (strcmp(name, "win-smtc-all") == 0) {
        s->target = TARGET_WINDOWS;
        s->src_smtc = true;
        s->cli_lastfm = true;
        s->cli_listenbrainz = true;
        s->cli_tealfm = true;
        return true;
    }
    if (strcmp(name, "linux-mpris-all") == 0) {
        s->target = TARGET_LINUX;
        s->src_mpris = true;
        s->cli_lastfm = true;
        s->cli_listenbrainz = true;
        s->cli_tealfm = true;
        return true;
    }
    return false;
}

static TargetKind resolve_target(TargetKind t) {
    if (t != TARGET_NATIVE) {
        return t;
    }
#ifdef _WIN32
    return TARGET_WINDOWS;
#else
    return TARGET_LINUX;
#endif
}

static const char *target_name(TargetKind t) {
    switch (t) {
        case TARGET_WINDOWS:   return "windows";
        case TARGET_LINUX:     return "linux";
        case TARGET_ARM_GLIBC: return "arm-glibc";
        default:               return "native";
    }
}

static const char *default_output_path(const BuildSpec *spec) {
    String_Builder sb = {0};
    sb_append_cstr(&sb, "build/scrobbler-");
    sb_append_cstr(&sb, target_name(spec->target));
    if (spec->src_yandex) sb_append_cstr(&sb, "-yandex");
    if (spec->src_smtc)   sb_append_cstr(&sb, "-smtc");
    if (spec->src_mpris)  sb_append_cstr(&sb, "-mpris");
    if (spec->cli_lastfm)       sb_append_cstr(&sb, "-lastfm");
    if (spec->cli_listenbrainz) sb_append_cstr(&sb, "-listenbrainz");
    if (spec->cli_tealfm)       sb_append_cstr(&sb, "-tealfm");
    if (spec->target == TARGET_WINDOWS) {
        sb_append_cstr(&sb, ".exe");
    }
    sb_append_null(&sb);
    return temp_strdup(sb.items);
}

static void collect_sources(const BuildSpec *s, File_Paths *srcs) {
    da_append(srcs, "src/main.c");
    da_append(srcs, "src/core/buf.c");
    da_append(srcs, "src/core/config.c");
    da_append(srcs, "src/core/json.c");
    da_append(srcs, "src/core/log.c");
    da_append(srcs, "src/core/platform.c");
    da_append(srcs, "src/core/registry.c");
    da_append(srcs, "src/core/scrobbler.c");

    if (s->cli_lastfm) {
        da_append(srcs, "src/core/md5.c");
    }

    if (s->target == TARGET_WINDOWS) {
        da_append(srcs, "src/core/http_winhttp.c");
    } else {
        da_append(srcs, "src/core/http_openssl.c");
    }

    if (s->src_yandex) da_append(srcs, "src/sources/yandex.c");
    if (s->src_smtc)   da_append(srcs, "src/sources/smtc.c");
    if (s->src_mpris)  da_append(srcs, "src/sources/mpris.c");

    if (s->cli_lastfm)       da_append(srcs, "src/clients/lastfm.c");
    if (s->cli_listenbrainz) da_append(srcs, "src/clients/listenbrainz.c");
    if (s->cli_tealfm)       da_append(srcs, "src/clients/tealfm.c");
}

static void append_module_defines(Cmd *cmd, const BuildSpec *s, bool msvc_style) {
    const char *p = msvc_style ? "/D" : "-D";
    if (s->src_yandex)       cmd_append(cmd, temp_sprintf("%sSCROBBLER_ENABLE_SOURCE_YANDEX", p));
    if (s->src_smtc)         cmd_append(cmd, temp_sprintf("%sSCROBBLER_ENABLE_SOURCE_SMTC", p));
    if (s->src_mpris)        cmd_append(cmd, temp_sprintf("%sSCROBBLER_ENABLE_SOURCE_MPRIS", p));
    if (s->cli_lastfm)       cmd_append(cmd, temp_sprintf("%sSCROBBLER_ENABLE_CLIENT_LASTFM", p));
    if (s->cli_listenbrainz) cmd_append(cmd, temp_sprintf("%sSCROBBLER_ENABLE_CLIENT_LISTENBRAINZ", p));
    if (s->cli_tealfm)       cmd_append(cmd, temp_sprintf("%sSCROBBLER_ENABLE_CLIENT_TEALFM", p));
}

static bool build_windows(const BuildSpec *s, const File_Paths *srcs, const char *out) {
    Cmd cmd = {0};
    bool use_msvc = true;

    if (s->cc_override && strstr(s->cc_override, "cl") == NULL) {
        use_msvc = false;
    }
#ifndef _MSC_VER
    if (!s->cc_override) {
        use_msvc = false;
    }
#endif

    if (use_msvc) {
        if (!mkdir_if_not_exists("build/obj")) return false;
        cmd_append(&cmd, s->cc_override ? s->cc_override : "cl.exe");
        cmd_append(&cmd, "/nologo", "/O2", "/W3", "/D_CRT_SECURE_NO_WARNINGS", "/Isrc");
        append_module_defines(&cmd, s, true);
        cmd_append(&cmd, "/Fo:build/obj/", temp_sprintf("/Fe:%s", out));
        for (size_t i = 0; i < srcs->count; i++) {
            cmd_append(&cmd, srcs->items[i]);
        }
        cmd_append(&cmd, "/link", "winhttp.lib", "ole32.lib");
        if (s->src_smtc) {
            cmd_append(&cmd, "runtimeobject.lib");
        }
    } else {
        cmd_append(&cmd, s->cc_override ? s->cc_override : "clang");
        cmd_append(&cmd, "-O2", "-Wall", "-Wextra", "-Isrc", "-D_CRT_SECURE_NO_WARNINGS");
        append_module_defines(&cmd, s, false);
        for (size_t i = 0; i < srcs->count; i++) {
            cmd_append(&cmd, srcs->items[i]);
        }
        cmd_append(&cmd, "-o", out, "-lwinhttp", "-lole32");
        if (s->src_smtc) {
            cmd_append(&cmd, "-lruntimeobject");
        }
    }

    return cmd_run_sync_and_reset(&cmd);
}

static bool build_linux(const BuildSpec *s, const File_Paths *srcs, const char *out) {
    Cmd cmd = {0};

    cmd_append(&cmd, s->cc_override ? s->cc_override : "cc");
    cmd_append(&cmd, "-O2", "-Wall", "-Wextra", "-Wshadow", "-Werror", "-Isrc");
    append_module_defines(&cmd, s, false);
    if (s->src_mpris) {
        cmd_append(&cmd,
                   "-I/usr/include/dbus-1.0",
                   "-I/usr/lib/x86_64-linux-gnu/dbus-1.0/include",
                   "-I/usr/lib64/dbus-1.0/include",
                   "-I/usr/lib/dbus-1.0/include");
    }
    for (size_t i = 0; i < srcs->count; i++) {
        cmd_append(&cmd, srcs->items[i]);
    }
    cmd_append(&cmd, "-o", out, "-lssl", "-lcrypto");
    if (s->src_mpris) {
        cmd_append(&cmd, "-ldbus-1");
    }
    return cmd_run_sync_and_reset(&cmd);
}

static const char *find_arm_cc(const BuildSpec *s) {
    const char *env;
    if (s->cc_override && *s->cc_override) {
        return s->cc_override;
    }
    env = getenv("SCROBBLER_ARM_CC");
    if (env && *env) {
        return env;
    }
    return "clang";
}

static bool build_arm_glibc(const BuildSpec *s, const File_Paths *srcs, const char *out) {
    const char *cc = find_arm_cc(s);
    const char *sysroot = s->sysroot ? s->sysroot : "toolchains/armhf-2.21";
    const char *arm_libs = s->arm_libs ? s->arm_libs : "toolchains/arm-libs";
    const char *inc_dir = temp_sprintf("%s/usr/arm-linux-gnueabihf/include", sysroot);
    const char *lib_dir = temp_sprintf("%s/usr/arm-linux-gnueabihf/lib", sysroot);
    const char *gcc_dir = temp_sprintf("%s/usr/lib/gcc", sysroot);
    Cmd cmd = {0};

    if (!file_exists(sysroot)) {
        nob_log(NOB_ERROR, "ARM sysroot not found at '%s'. Pass --sysroot=<path> or place armhf-2.21 in toolchains/.", sysroot);
        return false;
    }
    if (!file_exists(arm_libs)) {
        nob_log(NOB_ERROR, "ARM vendor libs not found at '%s' (need libssl.so.1.1 & libcrypto.so.1.1).", arm_libs);
        return false;
    }

    cmd_append(&cmd,
               cc,
               "--target=armv7-linux-gnueabihf",
               temp_sprintf("--sysroot=%s", sysroot),
               "-isystem", inc_dir,
               "-B", lib_dir,
               "-B", gcc_dir,
               "-Os",
               "-fno-pie",
               "-Wall", "-Wextra", "-Wshadow", "-Werror",
               "-Isrc");
    append_module_defines(&cmd, s, false);

    for (size_t i = 0; i < srcs->count; i++) {
        cmd_append(&cmd, srcs->items[i]);
    }

    cmd_append(&cmd,
               "-fuse-ld=lld",
               "-no-pie",
               "-static-libgcc",
               "-s",
               "-o", out,
               "-L", lib_dir,
               "-L", gcc_dir,
               "-L", arm_libs,
               "-l:libssl.so.1.1",
               "-l:libcrypto.so.1.1",
               "-Wl,--allow-shlib-undefined",
               "-Wl,-rpath,/system/vendor/quasar/libs");

    return cmd_run_sync_and_reset(&cmd);
}

int main(int argc, char **argv) {
    NOB_GO_REBUILD_URSELF(argc, argv);

    BuildSpec spec = {0};
    spec.target = TARGET_NATIVE;

    if (argc <= 1) {
        print_usage(argv[0]);
        return 0;
    }

    for (int i = 1; i < argc; i++) {
        const char *arg = argv[i];
        if (strcmp(arg, "-h") == 0 || strcmp(arg, "--help") == 0 || strcmp(arg, "help") == 0) {
            print_usage(argv[0]);
            return 0;
        } else if (strncmp(arg, "--target=", 9) == 0) {
            const char *v = arg + 9;
            if (strcmp(v, "native") == 0) spec.target = TARGET_NATIVE;
            else if (strcmp(v, "windows") == 0) spec.target = TARGET_WINDOWS;
            else if (strcmp(v, "linux") == 0) spec.target = TARGET_LINUX;
            else if (strcmp(v, "arm-glibc") == 0) spec.target = TARGET_ARM_GLIBC;
            else {
                nob_log(NOB_ERROR, "Unknown target '%s'", v);
                return 1;
            }
        } else if (strncmp(arg, "--source=", 9) == 0) {
            if (!parse_source(&spec, arg + 9)) return 1;
        } else if (strncmp(arg, "--client=", 9) == 0) {
            if (!parse_clients(&spec, arg + 9)) return 1;
        } else if (strncmp(arg, "--cc=", 5) == 0) {
            spec.cc_override = arg + 5;
        } else if (strncmp(arg, "--out=", 6) == 0) {
            spec.out_override = arg + 6;
        } else if (strncmp(arg, "--sysroot=", 10) == 0) {
            spec.sysroot = arg + 10;
        } else if (strncmp(arg, "--arm-libs=", 11) == 0) {
            spec.arm_libs = arg + 11;
        } else if (apply_preset(&spec, arg)) {
            /* preset applied */
        } else {
            nob_log(NOB_ERROR, "Unknown argument or preset '%s'", arg);
            print_usage(argv[0]);
            return 1;
        }
    }

    spec.target = resolve_target(spec.target);

    if (!spec.src_yandex && !spec.src_smtc && !spec.src_mpris) {
        nob_log(NOB_ERROR, "At least one --source is required (yandex, smtc, or mpris)");
        return 1;
    }
    if (spec.src_smtc && spec.target != TARGET_WINDOWS) {
        nob_log(NOB_ERROR, "Source 'smtc' is only supported on --target=windows");
        return 1;
    }
    if (spec.src_mpris && spec.target == TARGET_WINDOWS) {
        nob_log(NOB_ERROR, "Source 'mpris' is only supported on Linux targets");
        return 1;
    }
    if (!spec.cli_lastfm && !spec.cli_listenbrainz && !spec.cli_tealfm) {
        nob_log(NOB_ERROR, "At least one --client is required (lastfm, listenbrainz, tealfm)");
        return 1;
    }

    if (!mkdir_if_not_exists("build")) return 1;

    const char *out = spec.out_override ? spec.out_override : default_output_path(&spec);
    File_Paths srcs = {0};
    collect_sources(&spec, &srcs);

    nob_log(NOB_INFO, "Building %s (target=%s, %zu source files)",
            out, target_name(spec.target), srcs.count);

    bool ok = false;
    switch (spec.target) {
        case TARGET_WINDOWS:
            ok = build_windows(&spec, &srcs, out);
            break;
        case TARGET_LINUX:
            ok = build_linux(&spec, &srcs, out);
            break;
        case TARGET_ARM_GLIBC:
            ok = build_arm_glibc(&spec, &srcs, out);
            break;
        default:
            break;
    }

    if (!ok) {
        nob_log(NOB_ERROR, "Build failed");
        return 1;
    }

    nob_log(NOB_INFO, "Built %s", out);
    return 0;
}
