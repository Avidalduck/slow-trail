#pragma once
#include "world.h"
#include "habitat.h"
#include <math.h>

/* Anatomical landmarks in local metres, muzzle towards +Z. Construct the
 * silhouette first. Omit small markings and articulated joints at a distance. */
#define ANIMAL_CAP 1800
typedef struct {
    Vtx *v;
    int n;
    bool close;
    float bend;
} Pose;
typedef struct {
    float x, y, z;
} Joint;

static Joint joint(float x, float y, float z) {
    return (Joint){x, y, z};
}
static void facet(Pose *m, Joint a, Joint b, Joint c, unsigned rgb, float light) {
    float k = light / 255.f;
    m->n = mesh_tri(m->v, m->n, ANIMAL_CAP, a.x, a.y, a.z, b.x, b.y, b.z, c.x, c.y, c.z,
                    fminf(1, (rgb >> 16) * k), fminf(1, ((rgb >> 8) & 255) * k),
                    fminf(1, (rgb & 255) * k), 1);
}

/* Four bevelled cuts along a bone. Choose a well-conditioned perpendicular
 * in the dominant plane and shade according to the facet orientation. */
static void bone(Pose *m, Joint a, float r, Joint b, float s, unsigned rgb) {
    float x = b.x - a.x, y = b.y - a.y, z = b.z - a.z;
    float len = sqrtf(x * x + y * y + z * z);
    if (len < .0001f) return;
    x /= len;
    y /= len;
    z /= len;
    Joint u;
    if (fabsf(x) < .9f) {
        float k = 1.f / sqrtf(y * y + z * z);
        u = joint(0, -z * k, y * k);
    } else {
        float k = 1.f / sqrtf(y * y + x * x);
        u = joint(y * k, -x * k, 0);
    }
    Joint w = joint(y * u.z - z * u.y, z * u.x - x * u.z, x * u.y - y * u.x);
    Joint p[4] = {u, w, {-u.x, -u.y, -u.z}, {-w.x, -w.y, -w.z}};
    Joint lo[4], hi[4];
    for (int i = 0; i < 4; i++) {
        lo[i] = joint(a.x + r * p[i].x, a.y + r * p[i].y, a.z + r * p[i].z);
        hi[i] = joint(b.x + s * p[i].x, b.y + s * p[i].y, b.z + s * p[i].z);
    }
    for (int i = 0; i < 4; i++) {
        int j = (i + 1) % 4;
        float k = .86f + .14f * (p[i].y + p[j].y) + .08f * (p[i].x + p[j].x);
        if (r > 0) facet(m, lo[i], lo[j], hi[i], rgb, k);
        if (s > 0) facet(m, hi[i], lo[j], hi[j], rgb, k);
    }
    if (s > 0) {
        facet(m, hi[0], hi[1], hi[2], rgb, .85f);
        facet(m, hi[0], hi[2], hi[3], rgb, .85f);
    }
}

/* Loft two oval cross sections from shoulder to rump. Use a lower-contrast
 * shaded flank, a lit ridge and a separate belly colour. */
static void coat(Pose *m, float x, float y, float z, float w, float h, float d, unsigned fur,
                 unsigned belly) {
    static const float xs[] = {0, .83f, 1, .71f, 0, -.71f, -1, -.83f};
    static const float ys[] = {1, .71f, 0, -.72f, -1, -.72f, 0, .71f};
    static const float shade[] = {1.08f, 1, .87f, .72f, .62f, .72f, .86f, .99f};
    bool fine = m->close && w > .06f;
    int step = fine ? 1 : 2;
    Joint back = joint(x, y, z - d), front = joint(x, y, z + d);
    Joint a[8], b[8];
    for (int i = 0; i < 8; i += step) {
        a[i] = joint(x + xs[i] * w, y + ys[i] * h, z - d * .35f);
        b[i] = joint(a[i].x, a[i].y, z + d * .35f);
    }
    for (int i = 0; i < 8; i += step) {
        int j = (i + step) & 7;
        unsigned c = i >= 2 && i < 6 ? belly : fur;
        facet(m, back, a[i], a[j], c, shade[i] * .82f);
        facet(m, a[i], b[i], a[j], c, shade[i]);
        facet(m, b[i], b[j], a[j], c, shade[i] * .96f);
        facet(m, b[i], front, b[j], c, shade[i] * .91f);
    }
}
static void oval(Pose *m, float x, float y, float z, float w, float h, float d, unsigned rgb) {
    coat(m, x, y, z, w, h, d, rgb, rgb);
}
/* Small contrast points, eight triangles regardless of viewing range. */
static void dot_fur(Pose *m, float x, float y, float z, float w, float h, float d, unsigned c) {
    Joint a = joint(x - w, y, z), b = joint(x + w, y, z), p = joint(x, y, z + d), q = joint(x, y, z - d);
    for (int s = -1; s <= 1; s += 2) {
        Joint t = joint(x, y + s * h, z);
        float k = s == 1 ? 1 : .74f;
        facet(m, a, p, t, c, k);
        facet(m, p, b, t, c, k);
        facet(m, b, q, t, c, k);
        facet(m, q, a, t, c, k);
    }
}
static void eye(Pose *m, float x, float y, float z, float r, unsigned iris) {
    if (!m->close) return;
    dot_fur(m, x, y, z, r, r * 1.08f, r, iris);
    dot_fur(m, x + .14f * r, y + .26f * r, z + .64f * r, r * .29f, r * .31f, r * .29f, 0xfff5d6);
}
static void ear(Pose *m, Joint start, Joint tip, float radius, unsigned fur, unsigned inner) {
    bone(m, start, radius, tip, 0, fur);
    if (!m->close) return;
    Joint a = joint(start.x - radius * .52f, start.y, start.z + radius * .6f);
    Joint b = joint(start.x + radius * .52f, start.y, start.z + radius * .6f);
    facet(m, a, b,
          joint(.26f * start.x + .74f * tip.x, .26f * start.y + .74f * tip.y,
                .26f * start.z + .74f * tip.z + .25f * radius),
          inner, 1);
}

/* Diagonally paired steps. Front knees and rear hocks break in opposite
 * directions. The outside hoof stays down through the supporting half-cycle. */
static void gait(Pose *m, float t, float y, float width, float length, float r, unsigned upper,
                 unsigned lower, unsigned paw) {
    float stride = sinf(t), lift = cosf(t);
    for (int s = -1; s <= 1; s += 2)
        for (int f = -1; f <= 1; f += 2) {
            float x = width * s, z = f * length;
            float dz = stride * f * s * y * .23f;
            float rise = fmaxf(0, lift * f * s) * y * .13f;
            Joint hip = joint(x, y, z), foot = joint(x, r * .53f + rise, z + dz);
            if (m->close) {
                Joint knee = joint(x, y * .53f + rise * .5f, z + dz * .45f - f * y * .11f);
                if (m->bend) {
                    /* Swing the upper leg, then flex the hock in opposition.
                     * Paws stay attached and both bone lengths are fixed. */
                    float swing = m->bend * (s * .48f + f * .33f);
                    float a = cosf(swing), b = sinf(swing);
                    float dy = knee.y - hip.y, dz1 = knee.z - hip.z;
                    float sy = foot.y - knee.y, sz = foot.z - knee.z;
                    knee.y = hip.y + a * dy - b * dz1;
                    knee.z = hip.z + b * dy + a * dz1;
                    foot.y = knee.y + a * sy + b * sz;
                    foot.z = knee.z - b * sy + a * sz;
                }
                bone(m, hip, r * 1.48f, knee, r * .79f, upper);
                bone(m, knee, r * .85f, foot, r * .55f, lower);
                dot_fur(m, foot.x, foot.y, foot.z + r * .25f, r * .89f, r * .62f, r * 1.26f, paw);
            } else
                bone(m, hip, r * 1.2f, foot, r * .6f, lower);
        }
}
enum Body {
    FORM_DEER,
    FORM_RABBIT,
    FORM_SONG,
    FORM_FOX,
    FORM_GOAT,
    FORM_ELK,
    FORM_OWL,
    FORM_BEAR,
    FORM_MARMOT,
    FORM_LYNX,
    FORM_RAPTOR,
    FORM_SECRET,
    FORM_RAM,
    FORM_MOOSE,
    FORM_RACCOON,
    FORM_HERON,
    FORM_WOLF,
    FORM_CAT,
    FORM_OTTER,
    FORM_CORVID,
    FORM_BEAVER,
    FORM_SKUNK,
    FORM_QUILL,
    FORM_SQUIRREL,
    FORM_CHIP,
    FORM_PIKA,
    FORM_BADGER,
    FORM_WEASEL,
    FORM_BISON,
    FORM_TURKEY,
    FORM_GROUSE,
    FORM_JAY,
    FORM_DUCK,
    FORM_BAT,
    FORM_FROG,
    FORM_TURTLE,
    FORM_SCORPION,
    FORM_SPIDER,
    FORM_LIZARD,
    FORM_HORNED,
    FORM_GILA,
    FORM_IGUANA,
    FORM_GECKO,
    FORM_VIPER,
    FORM_SNAKE,
    FORM_RUNNER,
    FORM_QUAIL,
    FORM_JACK,
    FORM_JUMPER,
    FORM_MOUSE,
    FORM_RINGTAIL,
    FORM_BOAR,
    FORM_PRONG,
    FORM_MULE,
    FORM_BURRO,
    FORM_SNOWHARE,
    FORM_REINDEER,
    FORM_OX,
    FORM_VOLE,
    FORM_TERN,
    FORM_GULL,
    FORM_GOOSE
};
typedef struct {
    const char *name, *title;
    enum { WILD_COMMON, WILD_UNCOMMON, WILD_RARE, WILD_LEGENDARY } rarity;
    unsigned habitats;
    enum Body form;
    float size, zoom, pace, center;
    unsigned coat, trim;
    const char *note;
} Species;
static const Species species[] = {
#define ANIMAL(id, key, name, rank, ranges, shape, ...)                                                 \
    [id] = {key, name, WILD_##rank, ranges, FORM_##shape, __VA_ARGS__},
#include "species.def"
#undef ANIMAL
};
_Static_assert(sizeof species / sizeof species[0] == ANIMAL_KINDS, "Incomplete field guide");

static void ungulate(Pose *m, int kind, float t) {
    bool elk = kind == BULL_ELK || kind == REINDEER, goat = kind == ALPINE_GOAT;
    bool burro = kind == BURRO;
    unsigned hide = species[kind].coat;
    unsigned chest = goat || kind == VALLEY_DEER ? (goat ? hide : 0xae5f31) : species[kind].trim;
    unsigned sock = goat ? 0x6b5648 : kind == REINDEER ? 0xece2cf : 0x794732;
    float bob = .025f * cosf(t * 2), h = .95f + bob - (goat ? .20f : 0);
    float head = h + (goat ? .32f : .51f) + .05f * sinf(.49f * t);
    gait(m, t, h - .08f, .14f, .355f, goat ? .083f : .067f, hide, sock, 0x302530);
    coat(m, 0, h, 0, .234f, .298f, .715f, hide, goat ? 0xd2c8b2 : 0xe8c698);
    oval(m, 0, h + .055f, -.477f, .159f, .189f, .163f, 0xf6e2b9);
    bone(m, joint(0, h, -.55f), .073f, joint(0, h + (goat ? .18f : -.124f), -.713f), .024f, 0xffefd2);
    bone(m, joint(0, h + .047f, .296f), .222f, joint(0, head, .641f), .121f, chest);
    oval(m, 0, h - .017f, .361f, .197f, .254f, .233f, chest);
    if (elk) bone(m, joint(0, h + .19f, .464f), .211f, joint(0, h - .31f, .59f), 0, chest);
    if (burro) {
        bone(m, joint(0, h + .23f, .2f), .087f, joint(0, head + .105f, .5f), .074f, 0x34272a);
        bone(m, joint(0, h, -.58f), .044f, joint(.12f * sinf(t), .17f, -.83f), .079f, 0x362f2c);
    }
    coat(m, 0, head, .683f, .139f, .167f, .228f, chest, 0xe9c399);
    bone(m, joint(0, head - .02f, .755f), .125f, joint(0, head - .099f, .965f), .077f,
         goat ? 0xc8b89a : 0xa16641);
    dot_fur(m, 0, head - .085f, .972f, .074f, .058f, .059f, 0x2b2424);
    if (goat) bone(m, joint(0, head - .105f, .825f), .074f, joint(0, head - .33f, .79f), 0, 0x675849);
    for (int s = -1; s <= 1; s += 2) {
        bool broad = burro || kind == MULE_DEER;
        ear(m, joint(s * .105f, head + .087f, .615f),
            joint(s * (burro   ? .176f
                       : broad ? .388f
                               : .293f),
                  head + (burro   ? .494f
                          : broad ? .39f
                                  : .225f),
                  .51f),
            broad ? .121f : .081f, hide, 0x7f4338);
        eye(m, s * .115f, head + .03f, .793f, .033f, 0x231914);
        if (goat) {
            Joint bend = joint(s * .15f, head + .32f, .516f);
            bone(m, joint(s * .067f, head + .119f, .656f), .047f, bend, .032f, 0x453a35);
            bone(m, bend, .038f, joint(s * .173f, head + .3f, .37f), 0, 0x2c2525);
        } else if (kind == PRONGHORN) {
            Joint horn = joint(.129f * s, head + .39f, .626f);
            bone(m, joint(.061f * s, head + .12f, .63f), .057f, horn, .046f, 0x31252a);
            bone(m, horn, .052f, joint(.178f * s, head + .55f, .48f), 0, 0x31252a);
            bone(m, horn, .046f, joint(.151f * s, head + .42f, .767f), 0, 0x31252a);
            dot_fur(m, .112f * s, head - .064f, .739f, .055f, .044f, .144f, 0xffefdb);
        } else if (elk) {
            Joint a = joint(s * .08f, head + .123f, .625f), b = joint(s * .282f, head + .32f, .55f);
            Joint c = joint(s * .404f, head + .48f, .349f);
            bone(m, a, .044f, b, .037f, 0xc29a70);
            bone(m, b, .037f, c, .03f, 0xd9b997);
            bone(m, c, .032f, joint(s * .522f, head + .707f, .09f), 0, 0xeed6af);
            bone(m, b, .031f, joint(s * .309f, head + .573f, .63f), 0, 0xeed6af);
            bone(m, c, .028f, joint(s * .447f, head + .725f, .39f), 0, 0xeed6af);
            bone(m, a, .034f, joint(s * .137f, head + .302f, .798f), 0, 0xd8b993);
            if (kind == REINDEER) {
                Joint brow = joint(.175f * s, head + .282f, .94f);
                bone(m, a, .043f, brow, .026f, 0xc29a70);
                bone(m, brow, .031f, joint(.2f * s, head + .375f, 1.02f), 0, 0xe5d1b6);
                bone(m, c, .03f, joint(.321f * s, head + .845f, .14f), 0, 0xe5d1b6);
            }
        } else if (m->close && kind == VALLEY_DEER) {
            for (int i = -1; i < 2; i++)
                dot_fur(m, s * .216f, h + .087f + .025f * i, .168f * i, .021f, .03f, .042f, 0xffe6b2);
        }
    }
}
static void predator(Pose *m, int kind, float t) {
    enum Body form = species[kind].form;
    bool bear = form == FORM_BEAR, fox = form == FORM_FOX || form == FORM_WOLF;
    bool white = kind == POLAR_BEAR, cat = form == FORM_CAT;
    unsigned fur = species[kind].coat, bib = species[kind].trim;
    unsigned feet = white || kind == ARCTIC_FOX ? 0xd9d6ca : bear ? 0x342523 : fox ? 0x392526 : 0x845133;
    float h = .45f + .024f * sinf(t * 2), head = h + .143f + .024f * cosf(.69f * t);
    float w = bear ? .234f : form == FORM_WOLF ? .169f : .137f;
    if (white) head += .047f;
    gait(m, t, h - .049f, w * .62f, .269f, bear ? .109f : fox ? .051f : .078f, fur, feet, feet);
    coat(m, 0, h, 0, w, bear ? .227f : .163f, .524f, fur, bib);
    if (bear) {
        oval(m, 0, h + .081f, .201f, .225f, .209f, .29f, fur);
        oval(m, 0, h, -.343f, .185f, .205f, .215f, fur);
    }
    bone(m, joint(0, h, .206f), w * 1.14f, joint(0, head, .428f), w, fur);
    bone(m, joint(0, head, .396f), w * .92f, joint(0, h - .132f, .406f), 0, bib);
    float face = bear ? .165f : .131f;
    coat(m, 0, head, .466f, face, face, .19f, fur, bib);
    float nose = fox ? .758f : white ? .804f : bear ? .72f : .644f;
    bone(m, joint(0, head - .013f, .535f), face * .8f, joint(0, head - .056f, nose), face * .37f, bib);
    dot_fur(m, 0, head - .037f, nose, .043f, .032f, .035f, 0x211a20);
    for (int s = -1; s <= 1; s += 2) {
        float side = s * face;
        eye(m, side * .698f, head + .028f, .586f, .029f, 0x251b16);
        if (bear) {
            oval(m, side * .755f, head + .126f, .417f, .058f, .062f, .045f, fur);
            dot_fur(m, side * .755f, head + .137f, .447f, .041f, .039f, .027f,
                    white ? 0xbdbbad : 0x38232a);
        } else {
            float ears = kind == KIT_FOX ? .358f : kind == ARCTIC_FOX || cat ? .18f : .248f;
            Joint tip = joint(side * (kind == KIT_FOX ? 1.41f : 1.05f), head + ears, .381f);
            ear(m, joint(side * .685f, head + .071f, .437f), tip, .081f, fur, 0xe0a07e);
            if (!fox && !cat) {
                bone(m, tip, .019f, joint(side * 1.18f, head + .326f, .373f), 0, 0x261e1d);
                bone(m, joint(side * .795f, head, .48f), .081f, joint(side * 1.38f, head - .148f, .424f),
                     0, 0xf7dbb1);
                if (m->close)
                    for (int j = -2; j <= 2; j++)
                        dot_fur(m, s * w * .917f, h + .03f * cosf(j * 2), j * .084f, .017f, .029f, .022f,
                                feet);
            }
        }
    }
    if (cat) {
        Joint root = joint(0, h, -.34f), mid = joint(.12f * sinf(t), .17f, -.81f);
        bone(m, root, .047f, mid, .042f, fur);
        bone(m, mid, .043f, joint(.24f * sinf(t - .4f), .24f, -1.17f), .038f, 0x38261f);
    } else if (!bear) {
        float wag = sinf(t * .62f) * .165f;
        Joint root = joint(0, h + .047f, -.351f),
              middle = joint(wag * .58f, h - .042f, fox ? -.669f : -.464f);
        Joint tip = joint(wag, h - .105f, fox ? -.874f : -.57f);
        bone(m, root, .059f, middle, fox ? (form == FORM_WOLF ? .086f : .134f) : .065f, fur);
        bone(m, middle, fox ? (form == FORM_WOLF ? .087f : .135f) : .071f, tip, fox ? .086f : 0,
             fox ? fur : 0x382826);
        if (fox)
            bone(m, tip, .087f, joint(wag * 1.43f, h - .099f, -1.09f), 0,
                 kind == RED_FOX || kind == ARCTIC_FOX ? 0xffeccb : 0x2d2422);
    }
}
static void small_mammal(Pose *m, int kind, float t) {
    enum Body form = species[kind].form;
    bool hare = form == FORM_RABBIT || form == FORM_JACK || form == FORM_SNOWHARE;
    bool snow = form == FORM_SNOWHARE, pika = form == FORM_PIKA;
    unsigned fur = species[kind].coat, bib = species[kind].trim;
    float h = .209f + .039f * fabsf(sinf(t)), head = h + (hare ? .125f : .231f);
    float muzzle = hare ? .227f : .12f;
    coat(m, 0, h, -.047f, .151f, .178f, .31f, fur, bib);
    if (!hare) {
        oval(m, 0, h + .094f, .061f, .137f, .19f, .151f, fur);
        if (!pika) bone(m, joint(0, .118f, -.193f), .084f, joint(.08f, .055f, -.49f), .037f, 0x643622);
    } else
        oval(m, 0, h + .016f, -.3f, .076f, .076f, .091f, 0xfff1dc);
    coat(m, 0, head, muzzle, .119f, .111f, .158f, fur, bib);
    for (int s = -1; s <= 1; s += 2) {
        float x = .102f * s;
        oval(m, x, h - .052f, -.133f, .082f, .128f, .136f, fur);
        oval(m, x, .047f, -.056f, snow ? .076f : .052f, .042f, snow ? .218f : .15f, bib);
        Joint paw =
            joint(.061f * s + .055f * m->bend, hare ? .056f : h + .023f, .194f + s * .069f * m->bend);
        bone(m, joint(x * .866f, h + .012f, .097f), .051f, paw, .033f, fur);
        dot_fur(m, paw.x, paw.y, paw.z + .029f, .037f, .035f, .064f, bib);
        if (hare) {
            float twitch = .04f * sinf(t * 1.2f + s);
            float len = kind == JACKRABBIT            ? .61f
                        : kind == ARCTIC_HARE         ? .31f
                        : kind == MOUNTAIN_COTTONTAIL ? .355f
                                                      : .416f;
            Joint end = joint(x * 1.69f + twitch, head + len, muzzle - .198f);
            ear(m, joint(x * .59f, head + .074f, muzzle - .044f), end,
                kind == JACKRABBIT ? .102f : .069f, fur, snow ? 0xb3a0a4 : 0xe88f86);
            if (snow || form == FORM_JACK)
                bone(m, joint(end.x, end.y - .053f, end.z + .024f), .021f, end, 0, 0x34272a);
        } else {
            float r = pika ? .078f : .046f;
            dot_fur(m, x, head + .077f, muzzle - .046f, r, r, .045f, fur);
            if (m->close)
                dot_fur(m, x, head + .077f, muzzle - .018f, r * .61f, r * .61f, .026f, 0x673e31);
            if (kind == COLLARED_PIKA) dot_fur(m, x, h + .153f, .072f, .039f, .042f, .118f, bib);
        }
        eye(m, x * .849f, head + .019f, muzzle + .088f, .028f, 0x25191b);
        dot_fur(m, .032f * s, head - .029f, muzzle + .123f, .056f, .048f, .048f, 0xf3dfba);
    }
    dot_fur(m, 0, head, muzzle + .161f, .027f, .022f, .023f, hare ? 0xa45a52 : 0x38262a);
}
static void flight(Pose *m, int kind, float t) {
    const Species *a = species + kind;
    enum Body f = a->form;
    bool eagle = kind == BALD_EAGLE, owl = f == FORM_OWL, goose = f == FORM_GOOSE;
    bool raptor = f == FORM_RAPTOR, duck = f == FORM_DUCK, jay = f == FORM_JAY;
    unsigned back = a->coat, front = a->trim;
    unsigned head = eagle || goose || f == FORM_GULL || kind == OSPREY              ? 0xfff4e7
                    : kind == TURKEY_VULTURE || kind == CALIFORNIA_CONDOR           ? 0xc1543b
                    : kind == MALLARD || kind == LONGTAIL_DUCK || kind == VERMILION ? front
                    : kind == STELLERS_JAY || kind == ARCTIC_TERN                   ? 0x212432
                                                                                    : back;
    unsigned tip = kind == GLAUCOUS_GULL || kind == SNOWY_OWL ? 0xece9e2 : owl ? back : 0x272832;
    float beat = sinf(t), wrist = .15f * beat, lift = wrist + .254f * sinf(t - .54f);
    if (kind == CALIFORNIA_CONDOR || kind == TURKEY_VULTURE) lift *= .36f;
    float neck = goose ? (kind == TRUMPETER_SWAN ? .82f : .637f) : duck ? .398f : .31f;
    float y = goose ? .123f : .067f;
    coat(m, 0, 0, 0, duck ? .145f : .116f, .148f, .423f, back, duck ? 0xe4dacf : front);
    float radius = owl ? .168f : raptor ? .101f : .109f;
    if (duck || goose) bone(m, joint(0, 0, .14f), .099f, joint(0, y, neck), .06f, goose ? back : head);
    oval(m, 0, y, neck, radius, radius, .151f, head);
    if (jay) {
        unsigned crest = kind == WOODPECKER || kind == GILA_WOODPECKER ? 0xe53a19 : head;
        bone(m, joint(0, y + .068f, neck), .066f,
             joint(0, y + (kind == GILA_WOODPECKER ? .133f : .231f), neck - .128f), 0, crest);
    }
    for (int s = -1; s <= 1; s += 2) {
        if (owl) {
            oval(m, .068f * s, .081f, .411f, .083f, .107f, .049f, kind == NIGHT_OWL ? 0xffe4ae : front);
            dot_fur(m, .067f * s, .077f, .452f, .046f, .055f, .021f, 0xf2ae37);
            if (kind == NIGHT_OWL)
                ear(m, joint(.105f * s, .164f, .31f), joint(.151f * s, .28f, .23f), .058f, back,
                    0xaa8664);
        }
        if (kind == OSPREY || kind == HARLEQUIN_DUCK || kind == CANADA_JAY || kind == CACTUS_WREN)
            dot_fur(m, s * .087f, y + .032f, neck + .019f, .029f, .028f, .11f,
                    kind == OSPREY ? back : 0xfff2d4);
        eye(m, owl ? .066f * s : .081f * s, y + .02f, owl ? .469f : neck + .087f, owl ? .033f : .024f,
            0x201b21);
        Joint root = joint(0, .041f, .212f), tail = joint(0, 0, -.227f);
        Joint mid = joint(.384f * s, wrist + .048f, .243f),
              trailing = joint(.455f * s, wrist - .044f, -.174f);
        facet(m, root, tail, mid, back, 1.06f);
        facet(m, tail, mid, trailing, back, .91f);
        /* Each primary shares its trailing edge with the next. The folded
         * leading ridge keeps the wing legible edge-on. */
        Joint ridge = joint(.71f * s, .46f * wrist + .54f * lift + .054f, .2f);
        Joint edge = joint(.892f * s, lift, .148f);
        facet(m, mid, ridge, edge, back, 1.06f);
        int count = m->close ? 6 : 3;
        for (int j = 0; j < count; j++) {
            float r = (float)(j + 1) / count;
            Joint end = joint((.975f - .395f * r * r) * s, lift - .067f * r, .135f - .49f * r);
            Joint next = joint((fabsf(end.x) - .077f) * s, end.y + .014f, end.z - .031f);
            facet(m, mid, edge, end, j % 2 ? tip : back, .95f);
            facet(m, mid, end, next, tip, .84f);
            edge = next;
        }
        facet(m, mid, edge, trailing, back, .92f);
        unsigned fan = eagle ? 0xfff6d6 : kind == RED_TAIL ? 0xc36433 : tip;
        float end = f == FORM_TERN || kind == LONGTAIL_DUCK ? -.839f : jay ? -.736f : -.58f;
        facet(m, tail, joint(.19f * s, .051f, end), joint(0, .072f, f == FORM_CORVID ? -.725f : -.509f),
              fan, 1);
        if (m->close && (kind == CALIFORNIA_CONDOR || kind == SNOW_BUNTING || kind == GILA_WOODPECKER ||
                         kind == ROUGH_LEG))
            bone(m, mid, .034f, joint(.608f * s, .5f * (lift + wrist), .16f), .034f,
                 kind == ROUGH_LEG ? back : front);
    }
    unsigned bill = kind == TRUMPETER_SWAN || f == FORM_CORVID || jay ? 0x252328
                    : kind == ARCTIC_TERN                             ? 0xe65529
                                                                      : 0xf4aa39;
    float reach = kind == KINGFISHER || kind == WOODPECKER ? .327f : owl ? .21f : .247f;
    if (duck)
        oval(m, 0, y - .015f, neck + .172f, .076f, .036f, .116f, bill);
    else
        bone(m, joint(0, y - .01f, neck + .099f), .048f,
             joint(0, y - (raptor ? .08f : .036f), neck + reach), 0, bill);
}
/* A ram's tapered horns turn behind the jaw, then sweep out and forward. */
static void ram(Pose *m, int kind, float t) {
    unsigned wool = species[kind].coat, cream = species[kind].trim;
    float h = .8f + .026f * cosf(t * 2), head = h + .32f + .054f * sinf(.63f * t);
    gait(m, t, h - .04f, .177f, .365f, .081f, wool, cream, 0x32262b);
    coat(m, 0, h, 0, .296f, .336f, .75f, wool, cream);
    oval(m, 0, h + .013f, -.52f, .205f, .23f, .173f, 0xfff0cf);
    dot_fur(m, 0, h + .135f, -.632f, .067f, .114f, .097f, 0x402b25);
    bone(m, joint(0, h, .29f), .28f, joint(0, head, .573f), .183f, wool);
    coat(m, 0, head, .629f, .181f, .203f, .223f, wool, cream);
    bone(m, joint(0, head, .702f), .138f, joint(0, head - .125f, .92f), .092f, cream);
    dot_fur(m, 0, head - .122f, .943f, .073f, .054f, .05f, 0x382822);
    static const float curl[][4] = {{.097f, .129f, .68f, .095f},  {.184f, .291f, .566f, .121f},
                                    {.229f, .249f, .365f, .113f}, {.285f, .07f, .327f, .09f},
                                    {.323f, -.099f, .438f, .07f}, {.35f, -.139f, .64f, .056f},
                                    {.383f, -.04f, .749f, .037f}, {.41f, .09f, .725f, 0}};
    for (int s = -1; s <= 1; s += 2) {
        eye(m, s * .13f, head + .014f, .77f, .036f, 0x2c1b15);
        ear(m, joint(s * .114f, head + .078f, .573f), joint(s * .331f, head + .111f, .544f), .082f, wool,
            0x563932);
        for (int i = 1; i < 8; i++) {
            const float *a = curl[i - 1], *b = curl[i];
            bone(m, joint(s * a[0], head + a[1], a[2]), a[3], joint(s * b[0], head + b[1], b[2]), b[3],
                 i <= 2   ? 0xd5ab72
                 : i <= 5 ? 0xb58755
                          : 0xf2c991);
        }
    }
}
static void moose(Pose *m, float t) {
    float h = 1.05f + .022f * cosf(t * 2), head = h + .365f + .067f * sinf(t * .44f);
    gait(m, t, h - .053f, .186f, .394f, .074f, 0x52342a, 0xa5896b, 0x291f22);
    coat(m, 0, h, -.052f, .264f, .331f, .82f, 0x624030, 0x462e28);
    oval(m, 0, h + .158f, .272f, .266f, .324f, .409f, 0x53352a);
    oval(m, 0, h - .016f, -.485f, .23f, .257f, .32f, 0x573729);
    bone(m, joint(0, h + .057f, .291f), .288f, joint(0, head, .643f), .163f, 0x472e29);
    bone(m, joint(0, head - .079f, .656f), .104f, joint(0, head - .547f, .61f), 0, 0x352627);
    oval(m, 0, head, .675f, .175f, .186f, .254f, 0x57362b);
    bone(m, joint(0, head, .728f), .15f, joint(0, head - .11f, 1.021f), .138f, 0x79513e);
    oval(m, 0, head - .136f, .992f, .142f, .147f, .159f, 0x8a6045);
    for (int s = -1; s <= 1; s += 2) {
        dot_fur(m, .086f * s, head - .12f, 1.096f, .031f, .034f, .022f, 0x36262b);
        ear(m, joint(s * .108f, head + .083f, .548f), joint(s * .329f, head + .212f, .382f), .108f,
            0x513126, 0x96705c);
        eye(m, s * .152f, head + .047f, .764f, .031f, 0x1d1717);
        Joint stem = joint(s * .264f, head + .178f, .616f);
        bone(m, joint(s * .1f, head + .113f, .65f), .052f, stem, .062f, 0xc79869);
        /* Palm and tines fan out above each ear. */
        Joint edge = joint(.486f * s, head + .32f, 1.01f);
        for (int i = 0; i < 6; i++) {
            float u = (i + 1) / 6.f;
            Joint next = joint(s * (.486f + .238f * (4 * u * (1 - u))), head + .32f + .18f * u,
                               1.01f - .842f * u);
            facet(m, stem, edge, next, 0xdaba88, 1.f - .048f * i);
            if (m->close) bone(m, edge, .033f, next, .038f, 0xe8c797);
            Joint tip = joint(next.x + s * .094f, next.y + .17f + .039f * (i % 2), next.z - .04f);
            bone(m, next, .046f, tip, 0, 0xfbe3ac);
            edge = next;
        }
    }
}
static void raccoon(Pose *m, float t) {
    float h = .274f + .018f * cosf(t * 2), head = h + .044f + .047f * sinf(t * .65f);
    gait(m, t, h - .041f, .089f, .218f, .053f, 0x6b6258, 0x322e33, 0x211c22);
    coat(m, 0, h, -.043f, .171f, .192f, .422f, 0x837b70, 0x5e5653);
    oval(m, 0, head, .296f, .185f, .157f, .154f, 0xc8bda4);
    bone(m, joint(0, head - .018f, .345f), .089f, joint(0, head - .061f, .537f), .044f, 0xf6e8cd);
    dot_fur(m, 0, head - .053f, .54f, .052f, .034f, .039f, 0x25212b);
    for (int s = -1; s <= 1; s += 2) {
        dot_fur(m, s * .087f, head + .025f, .408f, .101f, .078f, .048f, 0x29232d);
        dot_fur(m, s * .161f, head - .002f, .347f, .036f, .059f, .095f, 0x29232d);
        eye(m, s * .081f, head + .036f, .444f, .03f, 0x130e0e);
        oval(m, s * .122f, head + .136f, .223f, .068f, .08f, .065f, 0xd9d0bf);
        dot_fur(m, s * .122f, head + .145f, .265f, .05f, .06f, .031f, 0x332a29);
        bone(m, joint(.019f * s, head + .107f, .418f), .016f, joint(.137f * s, head + .079f, .398f),
             .021f, 0xffebce);
    }
    /* A curved, counterbalancing tail with alternating dark bands. */
    float sway = .151f * sinf(t * .55f);
    Joint prev = joint(0, h, -.29f);
    float r = .068f;
    for (int i = 1; i <= 7; i++) {
        float u = i / 7.f;
        Joint next = joint(sway * u, h - .094f * u + .293f * u * u, -.29f - .522f * u);
        float radius = .108f - .186f * (u - .49f) * (u - .49f);
        bone(m, prev, r, next, radius, i % 2 ? 0x382f32 : 0xcebf9e);
        prev = next;
        r = radius;
    }
}
static void heron(Pose *m, float t) {
    float wrist = .21f * sinf(t), tip = .486f * sinf(t - .61f);
    coat(m, 0, 0, 0, .101f, .105f, .426f, 0x718697, 0xd1d3c5);
    /* Folded neck and extended legs distinguish the glide at a distance. */
    Joint elbow = joint(0, -.037f, .421f), bend = joint(0, .152f, .276f), head = joint(0, .226f, .501f);
    bone(m, joint(0, .016f, .093f), .08f, elbow, .071f, 0xe2ceb2);
    bone(m, elbow, .074f, bend, .056f, 0xccaa81);
    bone(m, bend, .058f, head, .048f, 0xe6d4b4);
    oval(m, 0, head.y, .516f, .072f, .069f, .142f, 0xf2efe2);
    bone(m, joint(0, .219f, .583f), .041f, joint(0, .202f, .943f), 0, 0xeb972d);
    for (int s = -1; s <= 1; s += 2) {
        eye(m, s * .055f, .242f, .556f, .017f, 0xe99427);
        bone(m, joint(s * .063f, .245f, .53f), .029f, joint(s * .056f, .273f, .221f), 0, 0x263242);
        bone(m, joint(.04f * s, -.054f, -.154f), .018f, joint(.069f * s, -.068f, -.899f), .01f,
             0x443131);
        Joint front = joint(.04f * s, .064f, .221f), back = joint(.06f * s, 0, -.274f);
        Joint mid = joint(.487f * s, wrist, .27f), aft = joint(.434f * s, wrist - .084f, -.235f);
        bone(m, front, .041f, mid, .032f, 0x9aafba);
        facet(m, front, back, mid, 0x9aafba, 1);
        facet(m, back, aft, mid, 0x546d80, 1);
        Joint edge = joint(1.047f * s, tip, .115f);
        bone(m, mid, .032f, edge, 0, 0x6b8296);
        facet(m, mid, aft, edge, 0x4a5d74, 1);
        int n = m->close ? 7 : 3;
        for (int j = 0; j < n; j++) {
            float u = (j + 1.f) / n;
            Joint end = joint((1.126f - .422f * u * u) * s, tip - .062f * u, .134f - .563f * u);
            facet(m, mid, edge, end, 0x263245, 1.05f - .055f * j);
            Joint notch = joint(end.x - .103f * s, end.y + .041f, end.z + .004f);
            facet(m, mid, end, notch, 0x3b4a5b, 1);
            edge = notch;
        }
        facet(m, mid, edge, aft, 0x3c5267, 1);
    }
}

static void sasquatch(Pose *m, float t) {
    unsigned fur = 0x52382f, palm = 0x34232a;
    float swing = sinf(t), step = cosf(t);
    float h = 1.12f + .044f * cosf(2 * t);
    bone(m, joint(0, h - .163f, 0), .335f, joint(0, h + .711f, .134f), .496f, fur);
    oval(m, 0, h + .646f, .111f, .541f, .337f, .469f, 0x47312b);
    oval(m, 0, h + .427f, .292f, .348f, .43f, .188f, 0x876148);
    oval(m, 0, h + .999f, .229f, .279f, .342f, .365f, fur);
    oval(m, 0, h + .947f, .468f, .207f, .234f, .144f, 0x9c7150);
    dot_fur(m, 0, h + .931f, .604f, .088f, .062f, .061f, 0x3f2b26);
    dot_fur(m, 0, h + .812f, .57f, .105f, .023f, .033f, 0x3f2926);
    for (int s = -1; s <= 1; s += 2) {
        float dz = s * (.305f * swing + .24f * m->bend), rise = fmaxf(0, s * step) * .158f;
        Joint hip = joint(.196f * s, h - .112f, 0),
              knee = joint(.245f * s, .613f + .56f * rise, dz * .46f + .127f);
        Joint foot = joint(.245f * s, .136f + rise, dz);
        bone(m, hip, .223f, knee, .173f, fur);
        bone(m, knee, .182f, foot, .131f, 0x422f2c);
        oval(m, foot.x, foot.y, foot.z + .111f, .143f, .122f, .307f, palm);
        Joint shoulder = joint(.444f * s, h + .662f, .11f),
              elbow = joint(.635f * s, h + .073f, .064f - .72f * dz);
        Joint wrist = joint(.635f * s, h - .438f, .218f - 1.39f * dz);
        oval(m, shoulder.x, shoulder.y, shoulder.z, .243f, .251f, .28f, fur);
        bone(m, shoulder, .224f, elbow, .145f, fur);
        bone(m, elbow, .183f, wrist, .107f, 0x45312c);
        oval(m, wrist.x, wrist.y - .085f, wrist.z, .106f, .162f, .148f, palm);
        eye(m, .089f * s, h + 1.011f, .578f, .043f, 0xfac261);
        bone(m, joint(.008f * s, h + 1.047f, .592f), .046f, joint(.223f * s, h + 1.088f, .523f), .051f,
             0x342522);
        if (m->close)
            for (int j = 0; j < 3; j++) {
                float z = .32f - .14f * j;
                bone(m, joint(.451f * s, h + .66f, z), .108f,
                     joint((.59f + .023f * j) * s, h + .38f, z - .03f), 0, 0x634331);
                dot_fur(m, foot.x + .061f * (j - 1), foot.y - .036f, foot.z + .326f, .043f, .055f, .079f,
                        palm);
            }
    }
}

#include "field_models.h"

/* Approach noise extends the startle radius, even in reverse. Creeping
 * below walking speed preserves the widest possible photo window. */
static int wariness(int kind) {
    return species[kind].rarity;
}
static float startle_range(int kind, float speed) {
    static const float quiet[] = {3, 6, 10, 17}, noise[] = {4, 6, 9, 9};
    int k = wariness(kind);
    return quiet[k] + noise[k] * fmaxf(0, fminf(1, (fabsf(speed) - 1.f) / 12.f));
}

static int articulated_mesh(Vtx *v, int kind, float phase, float time, float x, float y, float z,
                            float face, bool close, bool guide, bool hidden, float bend, float roll) {
    if (hidden && wariness(kind) == WILD_LEGENDARY) return 0;
    Pose m = {v, 0, close, bend};
    float t = time * species[kind].pace + phase;
    switch (species[kind].form) {
    case FORM_ELK:
    case FORM_DEER:
    case FORM_GOAT:
    case FORM_PRONG:
    case FORM_MULE:
    case FORM_REINDEER:
    case FORM_BURRO:
        ungulate(&m, kind, t);
        break;
    case FORM_RABBIT:
    case FORM_JACK:
    case FORM_SNOWHARE:
    case FORM_MARMOT:
    case FORM_PIKA:
        small_mammal(&m, kind, t);
        break;
    case FORM_SONG:
    case FORM_RAPTOR:
    case FORM_OWL:
    case FORM_CORVID:
    case FORM_JAY:
    case FORM_GULL:
    case FORM_TERN:
    case FORM_DUCK:
    case FORM_GOOSE:
        flight(&m, kind, t);
        break;
    case FORM_RAM:
        ram(&m, kind, t);
        break;
    case FORM_MOOSE:
        moose(&m, t);
        break;
    case FORM_RACCOON:
        raccoon(&m, t);
        break;
    case FORM_HERON:
        heron(&m, t);
        break;
    case FORM_SECRET:
        sasquatch(&m, t);
        break;
    case FORM_FOX:
    case FORM_WOLF:
    case FORM_BEAR:
    case FORM_LYNX:
    case FORM_CAT:
        predator(&m, kind, t);
        break;
    case FORM_BOAR:
    case FORM_BISON:
    case FORM_OX:
        range_herd(&m, kind, t);
        break;
    case FORM_SQUIRREL:
    case FORM_CHIP:
    case FORM_JUMPER:
    case FORM_MOUSE:
    case FORM_VOLE:
    case FORM_BEAVER:
    case FORM_OTTER:
    case FORM_WEASEL:
    case FORM_BADGER:
    case FORM_QUILL:
    case FORM_RINGTAIL:
    case FORM_SKUNK:
        brush_mammal(&m, kind, t);
        break;
    case FORM_SCORPION:
    case FORM_SPIDER:
        arachnid(&m, kind, t);
        break;
    case FORM_TURTLE:
    case FORM_FROG:
    case FORM_LIZARD:
    case FORM_HORNED:
    case FORM_GILA:
    case FORM_IGUANA:
    case FORM_GECKO:
        low_crawler(&m, kind, t);
        break;
    case FORM_SNAKE:
    case FORM_VIPER:
        serpent(&m, kind, t);
        break;
    case FORM_GROUSE:
    case FORM_QUAIL:
    case FORM_TURKEY:
    case FORM_RUNNER:
        ground_bird(&m, kind, t);
        break;
    case FORM_BAT:
        night_bat(&m, kind, t);
        break;
    }
    if (roll) {
        /* Roll the entire spine about the long axis, then settle the
         * lowest extremity on the contact plane instead of burying it. */
        float c = cosf(roll), s = sinf(roll), low = 100;
        float center = species[kind].center / species[kind].size;
        for (int i = 0; i < m.n; i++) {
            float u = v[i].x, h = v[i].y - center;
            v[i].x = u * c - h * s;
            v[i].y = h * c + u * s;
            if (v[i].y < low) low = v[i].y;
        }
        y -= low * species[kind].size;
    }
    float scale = guide ? species[kind].zoom : species[kind].size;
    float c = cosf(face) * scale, s = sinf(face) * scale;
    for (int i = 0; i < m.n; i++) {
        float lx = v[i].x, lz = v[i].z;
        v[i].x = x + c * lx + s * lz;
        v[i].y = y + v[i].y * scale;
        v[i].z = z - s * lx + c * lz;
        if (hidden) {
            v[i].r = .067f;
            v[i].g = .119f;
            v[i].b = .134f;
        }
    }
    return m.n;
}

static int animal_mesh(Vtx *v, int kind, float phase, float time, float x, float y, float z, float face,
                       bool close, bool guide, bool hidden) {
    return articulated_mesh(v, kind, phase, time, x, y, z, face, close, guide, hidden, 0, 0);
}
