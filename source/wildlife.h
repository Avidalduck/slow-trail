#pragma once
#include "world.h"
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
static void ungulate(Pose *m, int kind, float t) {
    bool elk = kind == BULL_ELK, goat = kind == ALPINE_GOAT;
    unsigned hide = goat ? 0xece0c6 : elk ? 0xac7643 : 0xc3743a;
    unsigned chest = goat ? 0xece0c6 : elk ? 0x5b392a : 0xae5f31;
    unsigned sock = goat ? 0x6b5648 : 0x794732;
    float bob = .025f * cosf(t * 2), h = .95f + bob - (goat ? .20f : 0);
    float head = h + (goat ? .32f : .51f) + .05f * sinf(.49f * t);
    gait(m, t, h - .08f, .14f, .355f, goat ? .083f : .067f, hide, sock, 0x302530);
    coat(m, 0, h, 0, .234f, .298f, .715f, hide, goat ? 0xd2c8b2 : 0xe8c698);
    oval(m, 0, h + .055f, -.477f, .159f, .189f, .163f, 0xf6e2b9);
    bone(m, joint(0, h, -.55f), .073f, joint(0, h + (goat ? .18f : -.124f), -.713f), .024f, 0xffefd2);
    bone(m, joint(0, h + .047f, .296f), .222f, joint(0, head, .641f), .121f, chest);
    oval(m, 0, h - .017f, .361f, .197f, .254f, .233f, chest);
    if (elk) bone(m, joint(0, h + .19f, .464f), .211f, joint(0, h - .31f, .59f), 0, 0x593829);
    coat(m, 0, head, .683f, .139f, .167f, .228f, chest, 0xe9c399);
    bone(m, joint(0, head - .02f, .755f), .125f, joint(0, head - .099f, .965f), .077f,
         goat ? 0xc8b89a : 0xa16641);
    dot_fur(m, 0, head - .085f, .972f, .074f, .058f, .059f, 0x2b2424);
    if (goat) bone(m, joint(0, head - .105f, .825f), .074f, joint(0, head - .33f, .79f), 0, 0x675849);
    for (int s = -1; s <= 1; s += 2) {
        ear(m, joint(s * .105f, head + .087f, .615f), joint(s * .293f, head + .225f, .51f), .081f, hide,
            0x7f4338);
        eye(m, s * .115f, head + .03f, .793f, .033f, 0x231914);
        if (goat) {
            Joint bend = joint(s * .15f, head + .32f, .516f);
            bone(m, joint(s * .067f, head + .119f, .656f), .047f, bend, .032f, 0x453a35);
            bone(m, bend, .038f, joint(s * .173f, head + .3f, .37f), 0, 0x2c2525);
        } else if (elk) {
            Joint a = joint(s * .08f, head + .123f, .625f), b = joint(s * .282f, head + .32f, .55f);
            Joint c = joint(s * .404f, head + .48f, .349f);
            bone(m, a, .044f, b, .037f, 0xc29a70);
            bone(m, b, .037f, c, .03f, 0xd9b997);
            bone(m, c, .032f, joint(s * .522f, head + .707f, .09f), 0, 0xeed6af);
            bone(m, b, .031f, joint(s * .309f, head + .573f, .63f), 0, 0xeed6af);
            bone(m, c, .028f, joint(s * .447f, head + .725f, .39f), 0, 0xeed6af);
            bone(m, a, .034f, joint(s * .137f, head + .302f, .798f), 0, 0xd8b993);
        } else if (m->close) {
            for (int i = -1; i < 2; i++)
                dot_fur(m, s * .216f, h + .087f + .025f * i, .168f * i, .021f, .03f, .042f, 0xffe6b2);
        }
    }
}
static void predator(Pose *m, int kind, float t) {
    bool bear = kind == TRAIL_BEAR, fox = kind == RED_FOX;
    unsigned fur = bear ? 0x603d30 : fox ? 0xe46726 : 0xbf8958;
    unsigned bib = bear ? 0x8d5b39 : 0xf6dfba;
    unsigned feet = bear ? 0x342523 : fox ? 0x392526 : 0x845133;
    float h = .45f + .024f * sinf(t * 2), head = h + .143f + .024f * cosf(.69f * t);
    float w = bear ? .234f : .137f;
    gait(m, t, h - .049f, w * .62f, .269f, bear ? .109f : fox ? .051f : .078f, fur, feet, feet);
    coat(m, 0, h, 0, w, bear ? .227f : .163f, .524f, fur, bib);
    if (bear) {
        oval(m, 0, h + .081f, .201f, .225f, .209f, .29f, 0x58372b);
        oval(m, 0, h, -.343f, .185f, .205f, .215f, 0x56362a);
    }
    bone(m, joint(0, h, .206f), w * 1.14f, joint(0, head, .428f), w, fur);
    bone(m, joint(0, head, .396f), w * .92f, joint(0, h - .132f, .406f), 0, bib);
    float face = bear ? .165f : .131f;
    coat(m, 0, head, .466f, face, face, .19f, fur, bib);
    float nose = fox ? .758f : bear ? .72f : .644f;
    bone(m, joint(0, head - .013f, .535f), face * .8f, joint(0, head - .056f, nose), face * .37f, bib);
    dot_fur(m, 0, head - .037f, nose, .043f, .032f, .035f, 0x211a20);
    for (int s = -1; s <= 1; s += 2) {
        float side = s * face;
        eye(m, side * .698f, head + .028f, .586f, .029f, 0x251b16);
        if (bear) {
            oval(m, side * .755f, head + .126f, .417f, .058f, .062f, .045f, 0x4c3029);
            dot_fur(m, side * .755f, head + .137f, .447f, .041f, .039f, .027f, 0x38232a);
        } else {
            Joint tip = joint(side * 1.05f, head + .248f, .381f);
            ear(m, joint(side * .685f, head + .071f, .437f), tip, .081f, 0x3c2927, 0xe0a07e);
            if (!fox) {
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
    if (!bear) {
        float wag = sinf(t * .62f) * .165f;
        Joint root = joint(0, h + .047f, -.351f),
              middle = joint(wag * .58f, h - .042f, fox ? -.669f : -.464f);
        Joint tip = joint(wag, h - .105f, fox ? -.874f : -.57f);
        bone(m, root, .059f, middle, fox ? .134f : .065f, fur);
        bone(m, middle, fox ? .135f : .071f, tip, fox ? .086f : 0, fox ? fur : 0x382826);
        if (fox) bone(m, tip, .087f, joint(wag * 1.43f, h - .099f, -1.09f), 0, 0xffeccb);
    }
}
static void small_mammal(Pose *m, int kind, float t) {
    bool hare = kind == MEADOW_RABBIT;
    unsigned fur = hare ? 0xb39981 : 0xa56437;
    float h = .209f + .039f * fabsf(sinf(t)), head = h + (hare ? .125f : .231f);
    float muzzle = hare ? .227f : .12f;
    coat(m, 0, h, -.047f, .151f, .178f, .31f, fur, 0xe2cda7);
    if (!hare) {
        oval(m, 0, h + .094f, .061f, .137f, .19f, .151f, fur);
        bone(m, joint(0, .118f, -.193f), .084f, joint(.08f, .055f, -.49f), .037f, 0x643622);
    } else
        oval(m, 0, h + .016f, -.3f, .076f, .076f, .091f, 0xfff1dc);
    coat(m, 0, head, muzzle, .119f, .111f, .158f, fur, 0xffe6c4);
    for (int s = -1; s <= 1; s += 2) {
        float x = .102f * s;
        oval(m, x, h - .052f, -.133f, .082f, .128f, .136f, fur);
        oval(m, x, .047f, -.056f, .052f, .042f, .15f, 0xdac195);
        Joint paw =
            joint(.061f * s + .055f * m->bend, hare ? .056f : h + .023f, .194f + s * .069f * m->bend);
        bone(m, joint(x * .866f, h + .012f, .097f), .051f, paw, .033f, fur);
        dot_fur(m, paw.x, paw.y, paw.z + .029f, .037f, .035f, .064f, 0xe8cfac);
        if (hare) {
            float twitch = .04f * sinf(t * 1.2f + s);
            ear(m, joint(x * .59f, head + .074f, muzzle - .044f),
                joint(x * 1.69f + twitch, head + .416f, muzzle - .198f), .069f, fur, 0xe88f86);
        } else
            dot_fur(m, x, head + .074f, muzzle - .045f, .044f, .045f, .035f, 0x5f3425);
        eye(m, x * .849f, head + .019f, muzzle + .088f, .028f, 0x25191b);
        dot_fur(m, .032f * s, head - .029f, muzzle + .123f, .056f, .048f, .048f, 0xf3dfba);
    }
    dot_fur(m, 0, head, muzzle + .161f, .027f, .022f, .023f, hare ? 0xa45a52 : 0x38262a);
}
static void flight(Pose *m, int kind, float t) {
    bool eagle = kind == BALD_EAGLE, owl = kind == NIGHT_OWL;
    unsigned back = owl ? 0x835d3d : eagle ? 0x513832 : 0x34638a;
    unsigned front = owl ? 0xeed8ab : eagle ? 0x4e3831 : 0xe67b36;
    unsigned head = eagle ? 0xfff4d5 : back;
    unsigned tip = owl ? 0x543a2b : eagle ? 0x30232b : 0x203347;
    float beat = sinf(t), wrist = .15f * beat, lift = wrist + .254f * sinf(t - .54f);
    coat(m, 0, 0, 0, .116f, .148f, .423f, back, front);
    float radius = owl ? .168f : .109f;
    oval(m, 0, .067f, .31f, radius, radius, .151f, head);
    for (int s = -1; s <= 1; s += 2) {
        if (owl) {
            oval(m, .068f * s, .081f, .411f, .083f, .107f, .049f, 0xffe4ae);
            dot_fur(m, .067f * s, .077f, .452f, .046f, .055f, .021f, 0xf2ae37);
            ear(m, joint(.105f * s, .164f, .31f), joint(.151f * s, .28f, .23f), .058f, back, 0xaa8664);
        }
        eye(m, owl ? .066f * s : .081f * s, owl ? .078f : .089f, owl ? .469f : .397f,
            owl ? .033f : .024f, 0x201b21);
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
        facet(m, tail, joint(.19f * s, .051f, -.58f), joint(0, .072f, -.509f), eagle ? 0xfff6d6 : tip,
              1);
    }
    bone(m, joint(0, .057f, .409f), .048f, joint(0, eagle ? -.013f : .031f, owl ? .523f : .554f), 0,
         0xf4aa39);
}
/* A ram's tapered horns turn behind the jaw, then sweep out and forward. */
static void ram(Pose *m, float t) {
    float h = .8f + .026f * cosf(t * 2), head = h + .32f + .054f * sinf(.63f * t);
    gait(m, t, h - .04f, .177f, .365f, .081f, 0x996a4e, 0xe4d6b5, 0x32262b);
    coat(m, 0, h, 0, .296f, .336f, .75f, 0x946348, 0xe8d8b2);
    oval(m, 0, h + .013f, -.52f, .205f, .23f, .173f, 0xfff0cf);
    dot_fur(m, 0, h + .135f, -.632f, .067f, .114f, .097f, 0x402b25);
    bone(m, joint(0, h, .29f), .28f, joint(0, head, .573f), .183f, 0x805139);
    coat(m, 0, head, .629f, .181f, .203f, .223f, 0x956648, 0xc69771);
    bone(m, joint(0, head, .702f), .138f, joint(0, head - .125f, .92f), .092f, 0xe0c3a1);
    dot_fur(m, 0, head - .122f, .943f, .073f, .054f, .05f, 0x382822);
    static const float curl[][4] = {{.097f, .129f, .68f, .095f},  {.184f, .291f, .566f, .121f},
                                    {.229f, .249f, .365f, .113f}, {.285f, .07f, .327f, .09f},
                                    {.323f, -.099f, .438f, .07f}, {.35f, -.139f, .64f, .056f},
                                    {.383f, -.04f, .749f, .037f}, {.41f, .09f, .725f, 0}};
    for (int s = -1; s <= 1; s += 2) {
        eye(m, s * .13f, head + .014f, .77f, .036f, 0x2c1b15);
        ear(m, joint(s * .114f, head + .078f, .573f), joint(s * .331f, head + .111f, .544f), .082f,
            0xb3855c, 0x563932);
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

typedef struct {
    const char *name, *title;
    enum { WILD_COMMON, WILD_UNCOMMON, WILD_RARE, WILD_LEGENDARY } rarity;
    const char *note;
    float size, zoom, pace, center;
    int limit;
} Species;

/* Cumulative weights out of 10,000 actual encounters. Keep the location
 * roll independent so a save has the same animals after chunks rebuild. */
static const Species species[] = {
    {"deer", "Valley deer", WILD_COMMON, "Look for pale spots along the flank.", 1, 1.53f, 3.5f, 1,
     1750},
    {"rabbit", "Meadow rabbit", WILD_COMMON, "Watch the ears turn between hops.", 1, 3.21f, 3.2f, .31f,
     4350},
    {"bird", "Western bluebird", WILD_COMMON, "Blue wings flash above the meadows.", .43f, 2.54f, 8.3f,
     0, 5500},
    {"fox", "Red fox", WILD_UNCOMMON, "Follow the white tip of its brush.", 1.07f, 2.67f, 4.2f, .48f,
     7150},
    {"goat", "Mountain goat", WILD_UNCOMMON, "Both sexes have swept-back horns.", 1.11f, 1.86f, 3.4f,
     .78f, 7900},
    {"elk", "Bull elk", WILD_UNCOMMON, "A dark mane frames a branching rack.", 1.32f, 1.32f, 2.7f, 1.27f,
     8500},
    {"owl", "Great horned owl", WILD_RARE, "Feather tufts give this owl its horns.", .80f, 2.25f, 3.9f,
     0, 8820},
    {"bear", "Brown bear", WILD_RARE, "Look for the hump over the shoulders.", 2.15f, 2.90f, 2.6f, .98f,
     9090},
    {"marmot", "Yellow-bellied marmot", WILD_UNCOMMON, "A high whistle warns the colony.", .89f, 4.21f,
     2.4f, .26f, 9700},
    {"lynx", "Canada lynx", WILD_RARE, "Wide paws leave oversized tracks.", 1.21f, 2.72f, 3.1f, .53f,
     9880},
    {"eagle", "Bald eagle", WILD_RARE, "Adults have a white head and tail.", 1.17f, 2.38f, 2.85f, 0,
     9999},
    {"Bigfoot", "Bigfoot", WILD_LEGENDARY, "One set of tracks. No trail leading in.", 1, 1.16f, 2.65f,
     1.36f, 10000},
    {"ram", "Bighorn ram", WILD_UNCOMMON, "Heavy horns curl around each ear.", 1.13f, 1.77f, 3.1f, .91f,
     2200},
    {"moose", "Bull moose", WILD_RARE, "Watch the bell swing below the throat.", 1.44f, 1.29f, 2.4f,
     1.52f, 6200},
    {"raccoon", "Raccoon", WILD_UNCOMMON, "A dark mask and a ringed tail.", .94f, 3.36f, 4.3f, .26f,
     2950},
    {"heron", "Great blue heron", WILD_UNCOMMON, "Long legs trail a folded neck in flight.", 1.06f,
     2.14f, 3.57f, 0, 5950},
};
_Static_assert(sizeof species / sizeof species[0] == ANIMAL_KINDS,
               "Need a field entry for every species");

static int species_roll(uint32_t key) {
    if (key % 100 >= 22) return -1;
    unsigned r = (key / 100) % 10000;
    /* Split parts of the three common rolls without changing placement
     * density or the original guide indices in existing save files. */
    static const uint8_t order[] = {VALLEY_DEER,      BIGHORN_RAM, RACCOON, MEADOW_RABBIT, SONGBIRD,
                                    GREAT_BLUE_HERON, MOOSE,       RED_FOX, ALPINE_GOAT,   BULL_ELK,
                                    NIGHT_OWL,        TRAIL_BEAR,  MARMOT,  LYNX,          BALD_EAGLE,
                                    BIGFOOT};
    _Static_assert(sizeof order == ANIMAL_KINDS, "One encounter roll per species");
    for (int i = 0; i < ANIMAL_KINDS; i++)
        if (r < (unsigned)species[order[i]].limit) return order[i];
    return -1;
}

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
    switch (kind) {
    case BULL_ELK:
    case VALLEY_DEER:
    case ALPINE_GOAT:
        ungulate(&m, kind, t);
        break;
    case MEADOW_RABBIT:
    case MARMOT:
        small_mammal(&m, kind, t);
        break;
    case SONGBIRD:
    case BALD_EAGLE:
    case NIGHT_OWL:
        flight(&m, kind, t);
        break;
    case BIGHORN_RAM:
        ram(&m, t);
        break;
    case MOOSE:
        moose(&m, t);
        break;
    case RACCOON:
        raccoon(&m, t);
        break;
    case GREAT_BLUE_HERON:
        heron(&m, t);
        break;
    case BIGFOOT:
        sasquatch(&m, t);
        break;
    default:
        predator(&m, kind, t);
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
