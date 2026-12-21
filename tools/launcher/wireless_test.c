/* Run with build.ps1 tools/launcher/wireless_test.c -Run. No device required. */
#define tough_main launcher_main
#include "launcher.c"
#undef tough_main

int tough_main(void) {
    if (!wifi_ip("192.168.1.50") || wifi_ip("1.2.3") || wifi_ip("1.2.3.256") ||
        wifi_ip("1.2.3.4:5555") || wifi_ip("1..3.4")) return 1;
    if (!wifi_port("65535") || wifi_port("65536") || wifi_port("0") || wifi_port("33x")) return 2;
    char addr[]="192.168.1.50:38921 device model:Phone transport_id:1";
    char mdns[]="adb-A-test._adb-tls-connect._tcp device model:Tablet";
    char dup[]="192.168.1.50:38921 device model:Phone";
    char offline[]="192.168.1.40:30000 offline";
    char usb[]="A123 device usb:123 model:Other";
    char emu[]="emulator-5554 device";
    usb_device(addr); usb_device(mdns); usb_device(dup);
    usb_device(offline); usb_device(usb); usb_device(emu);
    if (mobile.count!=3 || !wifi_serial(mobile.devices[0].serial) ||
        !wifi_serial(mobile.devices[1].serial) || wifi_serial(mobile.devices[2].serial)) return 3;
    if (!seq(mobile.devices[1].model,"Tablet")) return 4;
    return 0;
}
