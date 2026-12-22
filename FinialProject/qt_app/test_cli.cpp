#include "hw_interface.h"
#include "../drivers/smart_home_ioctl.h"
#include <cstdio>

int main() {
    HardwareInterface hw;
    printf("smart_home driver: %s\n", hw.isSmartHomeDriverOpen() ? "OPEN" : "SIM");
    printf("spi_demo driver  : %s\n", hw.isAdcDriverOpen() ? "OPEN" : "SIM");

    printf("\n--- Testing LED mask 0x05 (LED1 + LED3) ---\n");
    hw.setLedMask(0x05);

    printf("--- Testing Vault Unlock with wrong password ---\n");
    int r1 = hw.vaultUnlock("9999", true, true);
    printf("Result = %d (expected %d)\n", r1, VAULT_RES_WRONG_PWD);

    printf("--- Testing Vault Unlock with right password & auth ---\n");
    int r2 = hw.vaultUnlock("2026", true, true);
    printf("Result = %d (expected %d)\n", r2, VAULT_RES_OK);

    printf("--- Testing ADC Read ---\n");
    printf("ADC Sample = %d\n", hw.readAdcSample());

    printf("\n--- Kernel Black Box System Log (read) ---\n");
    printf("%s\n", hw.readBlackBoxLog().c_str());

    hw.vaultLock();
    return 0;
}
