// Whether Windows Firewall lets other devices reach this program. Only looks; changing it needs
// an administrator, so the window asks Windows to run netsh for that.
#include <windows.h>
#include <netfw.h>

// {E2B3C97F-6AE1-41AC-817A-F6F92166D7DD}, {98325047-C671-4174-8D81-DEFCD3F03186}, and so on.
static const GUID policy_class = { 0xE2B3C97F, 0x6AE1, 0x41AC, { 0x81, 0x7A, 0xF6, 0xF9, 0x21, 0x66, 0xD7, 0xDD } };
static const GUID policy_id = { 0x98325047, 0xC671, 0x4174, { 0x8D, 0x81, 0xDE, 0xFC, 0xD3, 0xF0, 0x31, 0x86 } };
static const GUID rule_id = { 0xAF230D27, 0xBABA, 0x4E42, { 0xAC, 0xED, 0xF5, 0x24, 0xF2, 0x2C, 0xFC, 0xE2 } };
static const GUID enum_id = { 0x00020404, 0, 0, { 0xC0, 0, 0, 0, 0, 0, 0, 0x46 } };

// 0: open, or it couldn't be told. 1: no rule lets it in. 2: a rule keeps it out.
// 3: Windows is set to refuse every incoming connection, whatever the rules say.
int bloodymirror_firewall(const wchar_t *exe) {
    HRESULT co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    INetFwPolicy2 *policy = NULL; INetFwRules *rules = NULL; IUnknown *u = NULL; IEnumVARIANT *each = NULL;
    int answer = 0; long now = 0; long need = 0;
    if (FAILED(CoCreateInstance(&policy_class, NULL, CLSCTX_INPROC_SERVER, &policy_id, (void **)&policy))) goto end;
    if (FAILED(policy->lpVtbl->get_CurrentProfileTypes(policy, &now))) goto end;
    for (long p = 1; p <= 4; p *= 2) {
        VARIANT_BOOL on = VARIANT_FALSE, all = VARIANT_FALSE; NET_FW_ACTION usual = NET_FW_ACTION_BLOCK;
        if (!(now & p)) continue;
        policy->lpVtbl->get_FirewallEnabled(policy, p, &on);
        policy->lpVtbl->get_BlockAllInboundTraffic(policy, p, &all);
        policy->lpVtbl->get_DefaultInboundAction(policy, p, &usual);
        if (on && all) { answer = 3; goto end; }
        if (on && usual == NET_FW_ACTION_BLOCK) need |= p;
    }
    if (!need) goto end;
    if (FAILED(policy->lpVtbl->get_Rules(policy, &rules)) || FAILED(rules->lpVtbl->get__NewEnum(rules, &u))
        || FAILED(u->lpVtbl->QueryInterface(u, &enum_id, (void **)&each))) goto end;
    answer = 1;
    long open = 0; VARIANT v; VariantInit(&v);
    while (each->lpVtbl->Next(each, 1, &v, NULL) == S_OK) {
        INetFwRule *r = NULL; BSTR app = NULL;
        if (v.vt == VT_DISPATCH && SUCCEEDED(v.pdispVal->lpVtbl->QueryInterface(v.pdispVal, &rule_id, (void **)&r))) {
            if (SUCCEEDED(r->lpVtbl->get_ApplicationName(r, &app)) && app && !lstrcmpiW(app, exe)) {
                VARIANT_BOOL on = VARIANT_FALSE; NET_FW_RULE_DIRECTION way = 0; NET_FW_ACTION what = 0; long where = 0, proto = 0;
                r->lpVtbl->get_Enabled(r, &on); r->lpVtbl->get_Direction(r, &way); r->lpVtbl->get_Action(r, &what);
                r->lpVtbl->get_Profiles(r, &where); r->lpVtbl->get_Protocol(r, &proto);
                if (on && way == NET_FW_RULE_DIR_IN && (where & need) && (proto == 6 || proto == 256)) {
                    if (what == NET_FW_ACTION_BLOCK) answer = 2; else open |= where;
                }
            }
            SysFreeString(app);
            r->lpVtbl->Release(r);
        }
        VariantClear(&v);
    }
    if (answer == 1 && (open & need) == need) answer = 0;
end:
    if (each) each->lpVtbl->Release(each);
    if (u) u->lpVtbl->Release(u);
    if (rules) rules->lpVtbl->Release(rules);
    if (policy) policy->lpVtbl->Release(policy);
    if (SUCCEEDED(co)) CoUninitialize();
    return answer;
}
