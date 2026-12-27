/* r126: selective NewInstance override with a 2-instruction call-site fingerprint.
 * r123 matched only ldr x8,[sp,#24] (0xf9400fe8), which also occurs in
 * RSRenderServiceStub::OnRemoteRequest (librender_service+0x34270c) and
 * librender_service_base, where returning a null BrokerRegistration broke
 * RSIConnectionToken unmarshalling ("CreateConnection failed, mainThread or
 * token is nullptr").  GameAware's call site has a unique following
 * instruction str x8,[x19] (0xf9000268 @ libGameAwareLayer.so+0x2f55c). */
.text
.hidden g_real_newinst
.global g_real_newinst
.global _ZN4OHOS18BrokerRegistration11NewInstanceERKNSt3__h12basic_stringIDsNS1_11char_traitsIDsEENS1_9allocatorIDsEEEERKNS_4sptrINS_13IRemoteObjectEEE
.type _ZN4OHOS18BrokerRegistration11NewInstanceERKNSt3__h12basic_stringIDsNS1_11char_traitsIDsEENS1_9allocatorIDsEEEERKNS_4sptrINS_13IRemoteObjectEEE, %function
_ZN4OHOS18BrokerRegistration11NewInstanceERKNSt3__h12basic_stringIDsNS1_11char_traitsIDsEENS1_9allocatorIDsEEEERKNS_4sptrINS_13IRemoteObjectEEE:
    ldr w10, [x30]
    ldr w12, [x30, #4]
    movz w11, #0x0fe8
    movk w11, #0xf940, lsl #16
    cmp w10, w11
    b.ne .Lr3_real
    movz w13, #0x0268
    movk w13, #0xf900, lsl #16
    cmp w12, w13
    b.eq .Lr3_null
.Lr3_real:
    adrp x16, g_real_newinst
    ldr x17, [x16, #:lo12:g_real_newinst]
    cbz x17, .Lr3_null
    br x17
.Lr3_null:
    str xzr, [x8]
    ret
.size _ZN4OHOS18BrokerRegistration11NewInstanceERKNSt3__h12basic_stringIDsNS1_11char_traitsIDsEENS1_9allocatorIDsEEEERKNS_4sptrINS_13IRemoteObjectEEE, .-_ZN4OHOS18BrokerRegistration11NewInstanceERKNSt3__h12basic_stringIDsNS1_11char_traitsIDsEENS1_9allocatorIDsEEEERKNS_4sptrINS_13IRemoteObjectEEE
