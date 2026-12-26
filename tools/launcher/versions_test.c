/* build.ps1 tools/launcher/versions_test.c -Run. No device or project required. */
#define tough_main launcher_main
#include "launcher.c"
#undef tough_main

int tough_main(void) {
    batch.active = 1;
    mobile.stage = APK_BUILD;
    mobile.action = APK_VERSION;
    char local[] = "TOUGH_VERSION com.example.game 2 1.1 release";
    batch_line(local);
    if (batch.local != 2 || !seq(mobile.package,"com.example.game")) return 1;
    if (version_timeout(89999999) || !version_timeout(90000000)) return 2;
    mobile.action = APK_ONLY;
    if (version_timeout(999999999)) return 3;
    mobile.stage = BATCH_INSTALL;
    if (version_timeout(999999999)) return 4;
    mobile.stage = BATCH_QUERY;
    if (!version_timeout(30000000)) return 5;
    batch.installed = -2;
    char other[] = "package:com.example.game.test versionCode:55";
    batch_line(other);
    if (batch_query_state(batch.installed,batch.local,0) != ABSENT) return 6;
    char older[] = "  package:com.example.game versionCode:1";
    batch_line(older);
    if (batch_query_state(batch.installed,batch.local,0) != QUEUED) return 7;
    if (batch_query_state(2,2,0) != CURRENT || batch_query_state(3,2,0) != CURRENT) return 8;
    batch.installed = -2;
    char error[] = "Error: package service unavailable";
    batch_line(error);
    if (batch_query_state(batch.installed,2,1) != FAILED) return 9;
    batch.active = 0;
    versions_open = 1;
    mobile.stage = VERSION_INFO;
    versions.count = 1;
    versions.rows[0].remote_code = -1;
    char partial[] = "  versionCode=1 minSdk=26";
    versions_line(partial);
    if (versions.rows[0].remote_code != 1) return 10;
    versions_done(1);
    if (!versions.rows[0].read_error || versions.rows[0].remote_code != -1) return 11;
    return 0;
}
