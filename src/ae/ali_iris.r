// KinoLens 电影光学镜头 v2.0.0 — Rez PiPL resource (identity macros in ali_iris_identity.h).
#include "AE_EffectVers.h"
#include "ali_iris_identity.h"

#define ATOM(key, length) longint = '8BIM'; longint = key; longint = 0; longint = length;
#define NUMBER(key, value) ATOM(key, 4) longint = value;
#define STRING_ATOM(key, start, end) ATOM(key, (end-start)/8) start: pstring; end: align long;

type 'PiPL' {
    longint = 0; longint = 12;
    NUMBER('kind', 'eFKT')
    STRING_ATOM('name', ns, ne)
    STRING_ATOM('catg', cs, ce)
    STRING_ATOM('ma64', es, ee)
    ATOM('ePVR', 4) integer = 2; integer = 0;
    ATOM('eSVR', 4) integer = PF_PLUG_IN_VERSION; integer = PF_PLUG_IN_SUBVERS;
    NUMBER('eVER', ALI_VERSION)
    ATOM('eINF', 2) integer = 0; align long;
    NUMBER('eGLO', ALI_FLAGS)
    NUMBER('eGL2', ALI_FLAGS2)
    STRING_ATOM('eMNA', ms, me)
    NUMBER('aeFL', 0)
};
resource 'PiPL' (16000) { ALI_NAME, ALI_CATEGORY, ALI_ENTRY, ALI_MATCH };
