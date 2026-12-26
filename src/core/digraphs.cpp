#include "digraphs.hpp"

namespace blit {

namespace {

// Characters one after another in Unicode from `from`, two letters for each.
// RFC 1345's, with those Vim added to it (the euro, the Arabic and Hebrew
// letters, Bopomofo); some characters have two pairs, the second kind in runs of their own.
struct Run {
    u32 from;
    std::string_view pairs;
};
constexpr Run kRuns[] = {
    {0x0001, "SHSXEXETEQAKBLBSHTLFVTFFCRSOSIDLD1D2D3D4NKSYEBCNEMSBECFSGSRSUSSP"}, {0x0023, "NbDO"}, {0x0040, "At"}, {0x005B, "<(//)>'>"},
    {0x0060, "'!"}, {0x007B, "(!!!!)'\?DTPAHOBHNHINNLSAESHSHJVSPDPURIS2S3DCP1P2TSCCMWSGEGSSGCSC"},
    {0x009B, "CISTOCPMACNS!ICtPdCuYeBBSE':Co-a<<NO--Rg'mDG+-2S3S''MyPI.M',1S-o"},
    {0x00BB, ">>141234\?IA!A'A>A\?A:AAAEC,E!E'E>E:I!I'I>I:D-N\?O!O'O>O\?O:*XO/U!U'"},
    {0x00DB, "U>U:Y'THssa!a'a>a\?a:aaaec,e!e'e>e:i!i'i>i:d-n\?o!o'o>o\?o:-:o/u!u'"},
    {0x00FB, "u>u:y'thy:A-a-A(a(A;a;C'c'C>c>C.c.C<c<D<d<D/d/E-e-E(e(E.e.E;e;E<"},
    {0x011B, "e<G>g>G(g(G.g.G,g,H>h>H/h/I\?i\?I-i-I(i(I;i;I.i.IJijJ>j>K,k,kkL'l'"},
    {0x013B, "L,l,L<l<L.l.L/l/N'n'N,n,N<n<'nNGngO-o-O(o(O\"o\"OEoeR'r'R,r,R<r<S'"},
    {0x015B, "s'S>s>S,s,S<s<T,t,T<t<T/t/U\?u\?U-u-U(u(U0u0U\"u\"U;u;W>w>Y>y>Y:Z'z'"}, {0x017B, "Z.z.Z<z<"}, {0x01A0, "O9o9OIoi"}, {0x01A6, "yr"},
    {0x01AF, "U9u9"}, {0x01B5, "Z/z/ED"}, {0x01CD, "A<a<I<i<O<o<U<u<"}, {0x01DE, "A1a1A7a7A3a3G/g/G<g<K<k<O;o;O1o1EZezj<"}, {0x01F4, "G'g'"},
    {0x02BF, ";S"}, {0x02C7, "'<"}, {0x02D8, "'('.'0';"}, {0x02DD, "'\""}, {0x0386, "A%"}, {0x0388, "E%Y%I%"}, {0x038C, "O%"},
    {0x038E, "U%W%i3A*B*G*D*E*Z*Y*H*I*K*L*M*N*C*O*P*R*"}, {0x03A3, "S*T*U*F*X*Q*W*J*V*a%e%y%i%u3a*b*g*d*e*z*y*h*i*k*l*m*n*c*o*p*r**s"},
    {0x03C3, "s*t*u*f*x*q*w*j*v*o%u%w%"}, {0x03D8, "'G,GT3t3M3m3K3k3P3p3"}, {0x03F4, "'%j3"}, {0x0401, "IOD%G%IEDSIIYIJ%LJNJTsKJ"},
    {0x040E, "V%DZA=B=V=G=D=E=Z%Z=I=J=K=L=M=N=O=P=R=S=T=U=F=H=C=C%S%Sc=\"Y=%\"JE"},
    {0x042E, "JUJAa=b=v=g=d=e=z%z=i=j=k=l=m=n=o=p=r=s=t=u=f=h=c=c%s%sc='y=%'je"}, {0x044E, "juja"}, {0x0451, "iod%g%iedsiiyij%ljnjtskj"},
    {0x045E, "v%dz"}, {0x0462, "Y3y3"}, {0x046A, "O3o3"}, {0x0472, "F3f3V3v3"}, {0x0480, "C3c3"}, {0x0490, "G3g3"},
    {0x05D0, "A+B+G+D+H+W+Z+X+TjJ+K%K+L+M%M+N%N+S+E+P%P+ZjZJQ+R+ShT+"}, {0x060C, ",+"}, {0x061B, ";+"}, {0x061F, "\?+"},
    {0x0621, "H'aMaHwHahyHa+b+tmt+tkg+hkx+d+dkr+z+s+snc+ddtjzHe+i+"}, {0x0640, "++f+q+k+l+m+n+h+w+j+y+:+\"+=+/+'+1+3+0+"}, {0x0670, "aS"},
    {0x067E, "p+"}, {0x06A4, "v+"}, {0x06AF, "gf"}, {0x06F0, "0a1a2a3a4a5a6a7a8a9a"}, {0x1E02, "B.b."}, {0x1E06, "B_b_"}, {0x1E0A, "D.d."},
    {0x1E0E, "D_d_D,d,"}, {0x1E1E, "F.f.G-g-H.h."}, {0x1E26, "H:h:H,h,"}, {0x1E30, "K'k'"}, {0x1E34, "K_k_"}, {0x1E3A, "L_l_"}, {0x1E3E, "M'm'M.m."},
    {0x1E44, "N.n."}, {0x1E48, "N_n_"}, {0x1E54, "P'p'P.p.R.r."}, {0x1E5E, "R_r_S.s."}, {0x1E6A, "T.t."}, {0x1E6E, "T_t_"}, {0x1E7C, "V\?v\?"},
    {0x1E80, "W!w!W'w'W:w:W.w."}, {0x1E8A, "X.x.X:x:Y.y.Z>z>"}, {0x1E94, "Z_z_h_t:w0y0"}, {0x1EA2, "A2a2"}, {0x1EBA, "E2e2E\?e\?"}, {0x1EC8, "I2i2"},
    {0x1ECE, "O2o2"}, {0x1EE6, "U2u2"}, {0x1EF2, "Y!y!"}, {0x1EF6, "Y2y2Y\?y\?"}, {0x1F00, ";',';!,!\?;\?,!:\?:"}, {0x2002, "1N1M3M4M6M"},
    {0x2009, "1T1H"}, {0x2010, "-1"}, {0x2013, "-N-M-3!2=2'6'9.99'\"6\"9:99\"/-/=oo"}, {0x2025, "..,."}, {0x2030, "%0"},
    {0x2032, "1'2'3'1\"2\"3\"Ca<1>1:X"}, {0x203E, "'-"}, {0x2044, "/f"}, {0x2057, "4'"}, {0x2070, "0S"},
    {0x2074, "4S5S6S7S8S9S+S-S=S(S)SnS0s1s2s3s4s5s6s7s8s9s+s-s=s(s)s"}, {0x20A4, "Li"}, {0x20A7, "Pt"}, {0x20A9, "W="}, {0x20AC, "=e"},
    {0x20BD, "=R"}, {0x2103, "oC"}, {0x2105, "co"}, {0x2109, "oF"}, {0x2116, "N0PO"}, {0x211E, "Rx"}, {0x2120, "SM"}, {0x2122, "TM"}, {0x2126, "Om"},
    {0x212B, "AO"}, {0x2153, "132315253545165618385878"}, {0x2160, "1R2R3R4R5R6R7R8R9RaRbRcR"}, {0x2170, "1r2r3r4r5r6r7r8r9rarbrcr"},
    {0x2190, "<--!->-v<>UD"}, {0x21D0, "<="}, {0x21D2, "=>"}, {0x21D4, "=="}, {0x2200, "FA"}, {0x2202, "dPTE"}, {0x2205, "/0DENB(-"}, {0x220B, "-)"},
    {0x220F, "*P"}, {0x2211, "+Z-2-+"}, {0x2217, "*-ObSbRT"}, {0x221D, "0(00-L-V"}, {0x2225, "PP"}, {0x2227, "ANOR(U)UInDI"}, {0x222E, "Io"},
    {0x2234, ".::.:R::"}, {0x223C, "\?1"}, {0x223E, "CG"}, {0x2243, "\?-"}, {0x2245, "\?="}, {0x2248, "\?2"}, {0x224C, "=\?"}, {0x2253, "HI"},
    {0x2260, "!==3"}, {0x2264, "=<>="}, {0x226A, "<**>"}, {0x226E, "!<!>"}, {0x2282, "(C)C"}, {0x2286, "(_)_"}, {0x2299, "0.02"}, {0x22A5, "-T"},
    {0x22C5, ".P"}, {0x22EE, ":3.3"}, {0x2302, "Eh"}, {0x2308, "<7>77<7>"}, {0x2310, "NI"}, {0x2312, "(A"}, {0x2315, "TR"}, {0x2320, "IuIl"},
    {0x2329, "<//>"}, {0x2423, "Vs"}, {0x2440, "1h3h2h4h"}, {0x2446, "1j2j3j4j"}, {0x2488, "1.2.3.4.5.6.7.8.9."},
    {0x2500, "hhHHvvVV3-3_3!3/4-4_4!4/drdRDrDRdldLDlLDuruRUrURuluLUlULvrvR"}, {0x2520, "Vr"}, {0x2523, "VRvlvL"}, {0x2528, "Vl"}, {0x252B, "VLdh"},
    {0x252F, "dHDh"}, {0x2533, "DHuh"}, {0x2537, "uHUh"}, {0x253B, "UHvh"}, {0x253F, "vH"}, {0x2542, "Vh"}, {0x254B, "VH"}, {0x2571, "FDBD"},
    {0x2580, "TB"}, {0x2584, "LB"}, {0x2588, "FB"}, {0x258C, "lB"}, {0x2590, "RB.S:S\?S"}, {0x25A0, "fSOSRORrRFRYRHRZRKRXsB"}, {0x25AC, "SROr"},
    {0x25B2, "UTuT"}, {0x25B6, "PRTr"}, {0x25BC, "DtdT"}, {0x25C0, "PLTl"}, {0x25C6, "DbDw"}, {0x25CA, "LZ0m"}, {0x25CE, "0o0M0L0R"},
    {0x25D8, "SnIc"}, {0x25E2, "FdBd"}, {0x2605, "*2*1"}, {0x261C, "<H"}, {0x261E, ">H"}, {0x263A, "0u0USU"}, {0x2640, "Fm"}, {0x2642, "Ml"},
    {0x2660, "cScHcDcC"}, {0x2669, "MdM8M2"}, {0x266D, "MbMxMX"}, {0x2713, "OK"}, {0x2717, "XX"}, {0x2720, "-X"}, {0x3000, "IS,_._+\"+_*_;_0_"},
    {0x300A, "<+>+<'>'<\">\"(\")\"=T=_(')'(I)I"}, {0x301C, "-\?"}, {0x3041, "A5a5I5i5U5u5E5e5O5o5kagakigikugukegekogosazasizisuzusezesozotada"},
    {0x3061, "tiditUtudutedetodonaninunenohabapahibipihubupuhebepehobopomamimu"}, {0x3081, "memoyAyayUyuyOyorarirurerowAwawiwewon5vu"},
    {0x309B, "\"505*5+5"}, {0x30A1, "a6A6i6I6u6U6e6E6o6O6KaGaKiGiKuGuKeGeKoGoSaZaSiZiSuZuSeZeSoZoTaDa"},
    {0x30C1, "TiDiTUTuDuTeDeToDoNaNiNuNeNoHaBaPaHiBiPiHuBuPuHeBePeHoBoPoMaMiMu"},
    {0x30E1, "MeMoYAYaYUYuYOYoRaRiRuReRoWAWaWiWeWoN6VuKAKEVaViVeVo.6-6*6+6"}, {0x3105, "b4p4m4f4d4t4n4l4g4k4h4j4q4x4zhchshr4z4c4s4a4o4e4"},
    {0x311E, "aieiauouanenaNeNeri4u4iuv4nGgn"}, {0x3220, "1c2c3c4c5c6c7c8c9c"}, {0xFB00, "fffifl"}, {0xFB05, "ftst"}, {0x00A1, "~!c|$$oxY-||"},
    {0x00A9, "cO"}, {0x00AC, "-,"}, {0x00AF, "-=~o"}, {0x00B2, "2233"}, {0x00B6, "pp~."}, {0x00B9, "11"}, {0x00BF, "~\?A`"}, {0x00C2, "A^A~A\"A@"},
    {0x00C8, "E`"}, {0x00CA, "E^E\"I`"}, {0x00CE, "I^I\""}, {0x00D1, "N~O`"}, {0x00D4, "O^O~"}, {0x00D7, "/\\"}, {0x00D9, "U`"}, {0x00DB, "U^"},
    {0x00DE, "Ip"}, {0x00E0, "a`"}, {0x00E2, "a^a~a\"a@"}, {0x00E8, "e`"}, {0x00EA, "e^e\"i`"}, {0x00EE, "i^"}, {0x00F1, "n~o`"}, {0x00F4, "o^o~"},
    {0x00F9, "u`"}, {0x00FB, "u^"}, {0x00FF, "y\""}, {0x1E80, "W`w`"}, {0x1EF2, "Y`y`"}, {0x20AC, "Eu"}, {0x20BD, "=P"},
};

u32 found(char a, char b) {
    for (const Run& r : kRuns)
        for (size_t i = 0; i + 1 < r.pairs.size(); i += 2)
            if (r.pairs[i] == a && r.pairs[i + 1] == b) return r.from + static_cast<u32>(i / 2);
    return 0;
}

}  // namespace

u32 digraph(u32 a, u32 b) {
    if (a < 0x20 || a > 0x7E || b < 0x20 || b > 0x7E) return b;
    const char x = static_cast<char>(a), y = static_cast<char>(b);
    if (const u32 cp = found(x, y)) return cp;
    if (a == ' ') return b | 0x80;
    if (const u32 cp = found(y, x)) return cp;
    return b;
}

}  // namespace blit
