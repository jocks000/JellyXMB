#include "assets.h"
#include "audio.h"
#include "bg.h"
#include "boot.h"
#include "config.h"
#include "i18n.h"
#include "jellyfin.h"
#include "xmb.h"

#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/ctrl.h>
#include <psp2/display.h>
#include <psp2/kernel/processmgr.h>
#include <stdlib.h>
#include <string.h>
#include <vita2d.h>

unsigned int _newlib_heap_size_user = 96 * 1024 * 1024;
int sceUserMainThreadStackSize = 1 * 1024 * 1024;

int main(void) {
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);

    SceAppUtilInitParam app_init;
    SceAppUtilBootParam app_boot;
    memset(&app_init, 0, sizeof(app_init));
    memset(&app_boot, 0, sizeof(app_boot));
    sceAppUtilInit(&app_init, &app_boot);

    vita2d_init_advanced(2 * 1024 * 1024);
    vita2d_set_clear_color(RGBA8(6, 7, 10, 255));

    SceCommonDialogConfigParam cd_param;
    sceCommonDialogConfigParamInit(&cd_param);
    sceCommonDialogSetConfigParam(&cd_param);

    JellyXMBConfig cfg;
    config_load(&cfg);
    i18n_set_lang(i18n_lang_from_code(cfg.language));

    JellyXMBAssets assets;
    assets_load(&assets);

    bg_init(cfg.theme_mode);
    audio_init(cfg.enable_xmb_sounds);
    jellyfin_net_init();

    boot_run_sequence(&assets);

    XmbState *xmb = (XmbState *)calloc(1, sizeof(XmbState));
    if (xmb) {
        xmb_init(xmb, &cfg, &assets);

        if (!cfg.first_boot_done) {
            boot_run_recovery_setup(&cfg, &assets, &xmb->jf_status, true);
        }

        xmb_connect_and_sync(xmb);

        while (!xmb->should_quit) {
            xmb_update_and_draw(xmb);
        }

        xmb_shutdown(xmb);
        free(xmb);
    }

    vita2d_wait_rendering_done();
    sceDisplayWaitVblankStart();
    jellyfin_net_shutdown();
    audio_shutdown();
    bg_shutdown();
    assets_unload(&assets);
    vita2d_wait_rendering_done();
    vita2d_fini();
    sceAppUtilShutdown();

    sceKernelExitProcess(0);
    return 0;
}
