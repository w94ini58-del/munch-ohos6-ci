extern void *dlsym(void *, const char *);
__attribute__((visibility("hidden"))) void *g_real_newinst;
__attribute__((constructor)) static void r3_game_stub_init(void) {
    g_real_newinst = dlsym((void *)-1L,
        "_ZN4OHOS18BrokerRegistration11NewInstanceERKNSt3__h12basic_stringIDsNS1_11char_traitsIDsEENS1_9allocatorIDsEEEERKNS_4sptrINS_13IRemoteObjectEEE");
}
