#pragma once
/* These bodies share the same joint, coat and LOD primitives as the original
 * animals. Keep silhouettes, limb counts and diagnostic markings at a distance.
 * Local metres, facing +Z. The caller supplies world scale and tumble pose. */

static void range_herd(Pose *m, int k, float t) {
    const Species *a = species + k;
    unsigned p = a->coat, q = a->trim;
    bool ox = k == MUSKOX, boar = k == JAVELINA;
    float h = (boar ? .43f : .73f) + .024f * sinf(2 * t), w = boar ? .235f : .344f;
    float head = h + .053f * sinf(t * .61f), z = boar ? .499f : .697f;
    gait(m, t, h - .05f, w * .6f, z * .62f, boar ? .083f : .106f, p, q, 0x342628);
    coat(m, 0, h, 0, w, w * 1.15f, z * 1.15f, p, boar ? p : q);
    oval(m, 0,
         h + (boar ? .069f
              : ox ? .051f
                   : .213f),
         z * .42f, w * 1.06f, w * 1.18f, z * .73f, boar ? p : q);
    if (ox) coat(m, 0, h * .64f, 0, .352f, .288f, .764f, p, q);
    if (!boar) bone(m, joint(0, head, z), .186f, joint(0, head - .456f, z + .09f), 0, q);
    oval(m, 0, head, z, w * .76f, w * .91f, w * .94f, boar ? p : q);
    bone(m, joint(0, head, z + .054f), w * .64f, joint(0, head - .101f, z + .356f), w * .41f, p);
    dot_fur(m, 0, head - .11f, z + .361f, w * .44f, w * .25f, .077f, 0x2f2224);
    for (int side = -1; side <= 1; side += 2) {
        eye(m, w * .61f * side, head + .041f, z + w * .46f, .031f, 0x160e14);
        if (boar) {
            ear(m, joint(side * .11f, head + .11f, z), joint(side * .18f, head + .262f, z - .093f),
                .072f, p, 0x966e62);
            bone(m, joint(.116f * side, h + .294f, .085f), .033f, joint(.2f * side, h - .083f, .325f),
                 .058f, q);
        } else {
            Joint root = joint(side * (ox ? .04f : .16f), head + .22f, z + .048f);
            Joint elbow = joint(side * .356f, head + (ox ? -.035f : .21f), z + .132f);
            bone(m, root, ox ? .109f : .078f, elbow, .056f, 0xe6c590);
            bone(m, elbow, .061f, joint(.458f * side, elbow.y + .222f, z + .164f), 0, 0xc5975f);
            if (m->close)
                for (int i = 0; i < 6; i++) {
                    float d = i * .159f - .385f;
                    bone(m, joint(side * .253f, h - .03f, d), .102f,
                         joint(side * .289f, ox ? .11f : .36f, d - .043f), 0, i % 2 ? p : q);
                }
        }
    }
}

static void brush_mammal(Pose *m, int k, float t) {
    const Species *a = species + k;
    unsigned p = a->coat, q = a->trim;
    enum Body f = a->form;
    bool longback = f == FORM_WEASEL || f == FORM_OTTER, small = f == FORM_MOUSE || f == FORM_VOLE;
    bool tree = f == FORM_SQUIRREL || f == FORM_CHIP, jump = f == FORM_JUMPER;
    bool stout = f == FORM_BADGER || f == FORM_QUILL || f == FORM_BEAVER;
    float h = a->center / a->size + .016f * cosf(t * 2);
    float w = stout ? .219f : longback ? .111f : .151f;
    float d = longback ? .509f : small ? .308f : .407f;
    float face = h + (tree || jump ? .151f : longback ? .09f : .048f) + .022f * sinf(.62f * t);
    float cheek = f == FORM_BADGER || f == FORM_RINGTAIL ? .168f : longback ? .117f : .137f;
    float z = d * .83f;
    gait(m, t, h - .02f, w * .58f, d * .49f, stout ? .061f : .043f, p, p, 0x3e2923);
    coat(m, 0, h, -.02f, w,
         stout      ? .2f
         : longback ? .111f
                    : .151f,
         d, p, f == FORM_QUILL || f == FORM_BADGER || f == FORM_SKUNK ? p : q);
    bone(m, joint(0, h, d * .23f), w * .82f, joint(0, face, z), cheek * .88f, p);
    coat(m, 0, face, z, cheek, cheek, cheek * 1.23f, p, q);
    float muzzle = z + cheek * (small || f == FORM_WEASEL ? 1.66f : 1.39f);
    bone(m, joint(0, face - .011f, z + .021f), cheek * .72f, joint(0, face - .035f, muzzle), .036f, q);
    dot_fur(m, 0, face - .022f, muzzle, .035f, .028f, .034f, 0x251d22);
    float wag = .108f * sinf(.65f * t);
    for (int side = -1; side <= 1; side += 2) {
        float x = side * cheek;
        if (f == FORM_RINGTAIL || f == FORM_BADGER || k == PACKRAT)
            dot_fur(m, x * .61f, face + .018f, z + cheek * .71f, .062f, .054f, .043f, 0x332c29);
        if (f == FORM_BADGER || f == FORM_CHIP || f == FORM_SKUNK) {
            float y = h + (f == FORM_CHIP ? .085f : .12f);
            bone(m, joint(w * .62f * side, y, -d * .66f), .031f,
                 joint(w * .75f * side, y + .008f, d * .49f), .035f, q);
            if (k == CHIPMUNK)
                bone(m, joint(w * .36f * side, y + .043f, -d * .63f), .025f,
                     joint(w * .43f * side, y + .051f, d * .39f), .02f, 0x362722);
        }
        if (f == FORM_BADGER && k != WOLVERINE)
            bone(m, joint(x * .73f, face + .08f, z + .018f), .042f,
                 joint(x * .38f, face - .02f, z + .162f), .024f, q);
        float r = f == FORM_MOUSE || f == FORM_RINGTAIL || jump ? .074f : tree ? .059f : .038f;
        oval(m, x * .72f, face + cheek * .79f, z - .04f, r, r * 1.16f, r * .72f, p);
        if (m->close)
            dot_fur(m, x * .72f, face + cheek * .84f, z - .04f + r * .53f, r * .69f, r * .72f, r * .37f,
                    0xbd876f);
        eye(m, x * .64f, face + .027f, z + cheek * .91f, jump || f == FORM_RINGTAIL ? .035f : .024f,
            0x1c1821);
        if (f == FORM_QUILL) {
            for (int i = 0; i < 9; i++) {
                float offset = i * .046f - .25f;
                Joint root = joint(.109f * side, h + .116f, offset);
                bone(m, root, .058f, joint(.22f * side, h + .24f + .044f * (i % 3), offset - .204f), 0,
                     i % 2 ? p : q);
            }
        }
        if (jump) {
            oval(m, .113f * side, h - .044f, -.147f, .087f, .139f, .139f, p);
            oval(m, .119f * side, .033f, .03f, .043f, .029f, .199f, q);
        }
    }
    Joint base = joint(0, h, -d * .69f);
    if (f == FORM_BEAVER) {
        bone(m, base, .071f, joint(wag * .32f, .047f, -.592f), .062f, p);
        oval(m, wag * .43f, .057f, -.655f, .132f, .048f, .28f, 0x48342c);
        dot_fur(m, 0, face - .077f, muzzle - .01f, .022f, .036f, .015f, 0xf9cea2);
    } else if (tree || f == FORM_SKUNK) {
        float r = f == FORM_CHIP ? .076f : .145f, lift = f == FORM_CHIP ? .336f : .588f;
        Joint tip = joint(wag, h + lift, -.204f), mid = joint(wag * .37f, h + lift * .46f, -.525f);
        bone(m, base, .059f, mid, r, p);
        bone(m, mid, r, tip, r * .88f, f == FORM_SKUNK ? q : p);
        bone(m, tip, r * .88f, joint(wag, h + lift - .019f, .073f), 0, f == FORM_SKUNK ? p : q);
        if (f == FORM_SKUNK) bone(m, mid, .066f, joint(wag, h + lift + .039f, -.352f), .058f, q);
    } else if (f == FORM_RINGTAIL) {
        Joint last = base;
        for (int i = 1; i <= 9; i++) {
            Joint next = joint(wag * i * .11f, h + .0046f * i * i, -d * .69f - i * .098f);
            bone(m, last, .071f, next, i == 9 ? .023f : .072f, i % 2 ? 0x35282b : q);
            last = next;
        }
    } else if (f != FORM_QUILL) {
        float length = jump ? .872f : small && f == FORM_VOLE ? .156f : f == FORM_BADGER ? .29f : .582f;
        float r = jump || small ? .018f : f == FORM_OTTER ? .096f : .066f;
        Joint half = joint(wag, .107f, base.z - .56f * length),
              end = joint(wag * 1.54f, .144f, base.z - length);
        bone(m, base, r, half, r * .82f, p);
        bone(m, half, r * .83f, end, .012f, k == ERMINE || k == LONGTAIL ? 0x302429 : p);
        if (jump) dot_fur(m, end.x, end.y, end.z, .039f, .045f, .108f, 0x3c3026);
    }
}

/* Pairs of opposing legs land in sequence. Pincers articulate separately
 * from the eight walking legs. Keep the stinger above the abdomen in profile. */
static void arachnid(Pose *m, int k, float t) {
    unsigned p = species[k].coat, q = species[k].trim;
    bool spider = k == TARANTULA, slim = k == BARK_SCORPION;
    float r = slim ? .072f : .115f, step = sinf(t);
    oval(m, 0, .165f, -.127f, spider ? .185f : r, spider ? .166f : r * .84f, spider ? .231f : .264f,
         spider ? q : p);
    coat(m, 0, .176f, .11f, .123f, .1f, .196f, p, q);
    for (int side = -1; side <= 1; side += 2) {
        for (int i = 0; i < 4; i++) {
            float u = i - 1.5f, reach = (spider ? .54f : .365f) - .04f * fabsf(u);
            float a = side * ((i & 1) ? step : -step);
            Joint knee = joint(side * reach * .71f, .23f + a * .05f + .08f * m->bend, u * .197f);
            Joint end = joint(side * reach, .026f + .064f * fmaxf(a, 0), u * .284f + .038f * a);
            bone(m, joint(.072f * side, .147f, u * .076f), spider ? .042f : .029f, knee, .03f, p);
            bone(m, knee, .033f, end, spider ? .017f : .01f, spider ? q : p);
        }
        eye(m, .062f * side, .212f, .232f, .023f, 0x120d1a);
        if (spider) {
            bone(m, joint(side * .06f, .16f, .196f), .046f, joint(side * .052f, .106f, .336f), 0, p);
            continue;
        }
        Joint elbow = joint(side * .239f, .186f, .26f);
        Joint claw = joint(side * (.248f + .028f * step), .213f + .036f * step, .462f);
        bone(m, joint(side * .073f, .165f, .138f), .033f, elbow, .043f, q);
        bone(m, elbow, .045f, claw, r * .69f, p);
        for (int j = -1; j <= 1; j += 2) {
            Joint knuckle = joint(claw.x + j * r * .64f, claw.y, claw.z + .103f);
            bone(m, claw, r * .51f, knuckle, r * .34f, p);
            bone(m, knuckle, r * .37f, joint(claw.x + j * (.018f + .011f * step), claw.y + .02f, .66f),
                 0, q);
        }
    }
    if (spider) return;
    Joint last = joint(0, .164f, -.222f);
    float radius = r * .63f;
    for (int i = 1; i <= 7; i++) {
        float angle = i * .475f;
        Joint next = joint((.066f * step + .05f * m->bend) * i / 7.f, .164f + .256f * (1 - cosf(angle)),
                           -.222f - .286f * sinf(angle));
        bone(m, last, radius, next, radius * .8f, i % 2 ? p : q);
        if (m->close) dot_fur(m, next.x, next.y, next.z, radius, radius, radius, p);
        last = next;
    }
    bone(m, last, radius, joint(last.x, .533f, -.062f), 0, 0x3a2026);
}

static void serpent(Pose *m, int k, float t) {
    unsigned p = species[k].coat, q = species[k].trim;
    bool viper = k != KING_SNAKE;
    float wave = .124f * sinf(t);
    Joint a = joint(wave, .137f, .616f);
    oval(m, a.x, a.y, a.z, viper ? .139f : .09f, .078f, .166f, p);
    for (int s = -1; s <= 1; s += 2)
        eye(m, a.x + s * (viper ? .088f : .064f), a.y + .023f, .672f, .022f, 0x1b1016);
    if (m->close)
        bone(m, joint(wave, .118f, .747f), .012f, joint(wave, .108f, .91f + .058f * sinf(t * 2)), 0,
             0xae3937);
    float r = .073f;
    int segments = m->close ? 24 : 12;
    for (int i = 1; i <= segments; i++) {
        float u = (float)i / segments;
        float new_r = .084f * (1 - u * u * .8f);
        float x = .124f * sinf(t - u * 11.f) + .093f * sinf(u * 11.f);
        Joint b = joint(x, new_r + .015f + .04f * fmaxf(0, 1 - u * 6) + m->bend * .09f * sinf(6 * u),
                        .616f - 1.48f * u);
        bone(m, a, r, b, new_r, (i % 3 == 0) ? q : p);
        if (k == DIAMONDBACK && m->close && i % 3 == 1)
            dot_fur(m, x, b.y + new_r * .91f, b.z, .049f, .019f, .059f, q);
        a = b;
        r = new_r;
    }
    if (viper)
        for (int i = 0; i < 4; ++i) {
            Joint b = joint(a.x + .01f * sinf(t * 8), a.y + .041f, a.z - .036f);
            bone(m, a, .041f - i * .005f, b, .032f - i * .005f, i % 2 ? 0xf5c681 : 0x674527);
            a = b;
        }
}

static void low_crawler(Pose *m, int k, float t) {
    const Species *a = species + k;
    enum Body f = a->form;
    unsigned p = a->coat, q = a->trim;
    bool shell = f == FORM_TURTLE, frog = f == FORM_FROG, horn = f == FORM_HORNED;
    bool thick = f == FORM_GILA || k == CHUCKWALLA || horn;
    float w = shell ? .277f : frog ? .224f : thick ? .206f : .136f;
    float h = (shell ? .207f : .15f) + .012f * sinf(t);
    float len = frog ? .305f : .414f;
    float head = h + (frog ? .091f : .04f) + .022f * sinf(t * .59f);
    float z = len + .048f, cheek = frog ? .204f : shell ? .103f : horn ? .165f : .128f;
    coat(m, 0, h, 0, w, shell ? .207f : frog ? .158f : .112f, len, p, q);
    bone(m, joint(0, h, .114f), .089f, joint(0, head, z), .071f, p);
    unsigned mask = k == COLLARED_LIZARD || k == CHUCKWALLA ? q : p;
    coat(m, 0, head, z, cheek, frog ? .12f : .091f, .182f, mask, q);
    if (f == FORM_IGUANA || k == COLLARED_LIZARD) {
        for (int i = 0; i < 6; i++) {
            float base = .27f - i * .091f;
            if (k == COLLARED_LIZARD) {
                if (i == 0 || i == 2) oval(m, 0, h + .02f, base, w * .99f, .119f, .033f, 0x252126);
            } else
                bone(m, joint(0, h + .088f, base), .039f, joint(0, h + .197f - .008f * i, base - .066f),
                     0, q);
        }
    }
    for (int s = -1; s <= 1; s += 2) {
        if (frog) oval(m, s * .119f, head + .076f, z, .076f, .071f, .064f, q);
        eye(m, s * cheek * .71f, head + (frog ? .085f : .03f), z + .067f,
            frog || f == FORM_GECKO ? .04f : .024f, 0x171920);
        if (horn) {
            for (int i = 0; i < 4; i++) {
                float u = i * .056f;
                bone(m, joint(s * (.04f + u * .57f), head + .044f, z - u * .34f), .039f,
                     joint(s * (.091f + u), head + .17f - u * .44f, z - .168f), 0, q);
            }
        }
        for (int j = -1; j <= 1; j += 2) {
            float beat = s * j * sinf(t), depth = j * len * .55f;
            Joint knee =
                joint(s * (w + .101f), h + .02f + .041f * beat + .07f * m->bend, depth - j * .081f);
            Joint foot =
                joint(s * (w + .156f), .029f + .047f * fmaxf(0, beat), depth + .099f * beat + j * .109f);
            float size = shell ? .072f : frog && j < 0 ? .096f : .043f;
            bone(m, joint(s * w * .61f, h, depth), size * 1.23f, knee, size, p);
            bone(m, knee, size, foot, .027f, p);
            dot_fur(m, foot.x, foot.y, foot.z + .037f, .054f, .028f, .081f, q);
        }
        if (m->close || shell || f == FORM_GILA)
            for (int j = -2; j <= 2; j++) {
                float u = j * .106f;
                if (shell)
                    bone(m, joint(.024f * s, h + .198f - fabsf(u) * .29f, u), .016f,
                         joint(s * (w - .033f - fabsf(u) * .23f), h + .074f, u - .058f), .019f, q);
                else
                    dot_fur(m, s * w * (.77f - .27f * fabsf((float)j) * .32f), h + .08f, u,
                            f == FORM_GILA ? .072f : .03f, .033f, .041f, q);
            }
    }
    if (frog || shell) return;
    Joint prev = joint(0, h, -.204f);
    float radius = thick ? .103f : .073f;
    float tail = horn ? .3f : f == FORM_GECKO || thick ? .57f : k == WHIPTAIL ? 1.084f : .86f;
    for (int i = 1; i <= 8; i++) {
        float u = i * .125f;
        Joint point = joint(u * .182f * sinf(t * .68f - u * 3),
                            h * .75f + u * (k == ZEBRA_LIZARD ? .26f : -.071f), -.204f - tail * u);
        float size = (f == FORM_GECKO ? .122f : thick ? .105f : .077f) * (1 - u * u);
        unsigned band = k == ZEBRA_LIZARD                     ? (i % 2 ? 0x28232a : 0xfff1ce)
                        : i % 2 && (thick || f == FORM_GECKO) ? q
                                                              : p;
        bone(m, prev, radius, point, size, band);
        radius = size;
        prev = point;
    }
}

static void ground_bird(Pose *m, int k, float t) {
    const Species *a = species + k;
    unsigned p = a->coat, q = a->trim;
    bool runner = k == ROADRUNNER, turkey = k == WILD_TURKEY;
    float h = .415f + .024f * sinf(t * 2), neck = runner ? .249f : turkey ? .289f : .162f;
    float head = h + neck + .03f * sinf(t);
    float z = runner ? .389f : .296f;
    coat(m, 0, h, -.03f, runner ? .132f : .216f, runner ? .131f : .185f, .436f, p, q);
    bone(m, joint(0, h, .124f), .12f, joint(0, head, z), .079f, turkey ? 0xbb3426 : p);
    oval(m, 0, head, z, .118f, .113f, .14f, turkey ? 0x687584 : p);
    bone(m, joint(0, head, .076f + z), .058f, joint(0, head - .04f, z + (runner ? .34f : .216f)), 0,
         runner ? 0x372526 : 0xbb7435);
    if (k == GAMBELS_QUAIL) {
        Joint u = joint(0, head + .214f, z + .083f);
        bone(m, joint(0, head + .072f, z), .021f, u, .027f, 0x29232b);
        bone(m, u, .038f, joint(0, head + .149f, z + .164f), .023f, 0x29232b);
    }
    if (turkey) bone(m, joint(0, head, z + .052f), .055f, joint(0, h, z + .059f), 0, 0xe84434);
    if (runner) bone(m, joint(0, head + .062f, z), .068f, joint(0, head + .186f, z - .18f), 0, 0x443229);
    for (int s = -1; s <= 1; s += 2) {
        eye(m, s * .087f, head + .019f, z + .068f, .028f, 0x201820);
        if (k == SPRUCE_GROUSE || k == ROCK_PTARMIGAN)
            dot_fur(m, s * .088f, head + .051f, z + .057f, .023f, .023f, .081f,
                    k == SPRUCE_GROUSE ? 0xd72d16 : 0x201820);
        oval(m, s * (runner ? .1f : .154f), h + .013f, -.091f, .069f, .108f, .281f, p);
        for (int i = 0; i < (m->close ? 4 : 1); i++)
            dot_fur(m, s * (runner ? .156f : .21f), h + .028f - i * .015f, .041f - i * .057f, .017f,
                    .021f, .038f, q);
        float step = s * sinf(t);
        Joint ankle =
            joint(.086f * s, .032f + .122f * fmaxf(0, step), .033f + (runner ? .163f : .099f) * step);
        Joint knee = joint(.086f * s, .203f, -.063f + .045f * step + .112f * m->bend);
        bone(m, joint(knee.x, h, 0), .043f, knee, .025f, p);
        bone(m, knee, .024f, ankle, .016f, 0xac6944);
        bone(m, ankle, .022f, joint(ankle.x, ankle.y, ankle.z + .112f), 0, 0xb6753e);
    }
    if (runner)
        bone(m, joint(0, h, -.157f), .108f, joint(0, h + .18f, -1.026f), .034f, p);
    else {
        float rise = turkey ? .534f : .172f, spread = turkey ? .53f : .24f;
        for (int i = -5; i <= 5; i++) {
            float u = i * .2f;
            Joint end = joint(u * spread, h + rise * (1 - .84f * u * u), turkey ? -.535f : -.621f);
            bone(m, joint(0, h, -.231f), .035f, end, .058f, i % 2 ? q : p);
            if (m->close) dot_fur(m, end.x, end.y, end.z, .056f, .06f, .047f, q);
        }
    }
}

static void night_bat(Pose *m, int k, float t) {
    unsigned p = species[k].coat, q = species[k].trim;
    oval(m, 0, 0, 0, .118f, .106f, .222f, p);
    oval(m, 0, .061f, .129f, .108f, .088f, .113f, q);
    for (int s = -1; s <= 1; s += 2) {
        ear(m, joint(s * .064f, .108f, .135f), joint(s * .149f, k == PALLID_BAT ? .317f : .246f, .093f),
            .059f, p, q);
        eye(m, s * .062f, .082f, .194f, .021f, 0x261b20);
        Joint root = joint(0, 0, .09f), wrist = joint(s * .493f, .22f * sinf(t), .266f);
        bone(m, root, .037f, wrist, .023f, p);
        Joint last = joint(s * .987f, .414f * sinf(t - .41f), .013f);
        for (int j = 0; j < 4; j++) {
            Joint mid = joint(last.x - .14f * s, last.y * .7f, -.058f - j * .056f);
            Joint next =
                joint(s * (.75f - .221f * j), .32f * sinf(t - .6f) * (1 - .21f * j), -.221f - .051f * j);
            facet(m, wrist, last, mid, q, .88f);
            facet(m, wrist, mid, next, p, 1);
            if (m->close) bone(m, wrist, .018f, last, 0, 0x352129);
            last = next;
        }
        facet(m, root, wrist, last, p, .81f);
    }
}
