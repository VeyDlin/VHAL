#include <Utilities/Data/RegisterMap/RegisterMapBinding.h>
#include "SimCheck.h"
#include <cstdio>
#include <type_traits>


// The width the recursive list could not hold: 256 entries, written the way a user writes a map, as one expression of
// 256 chained Entry calls on RegisterMapBuilder, with no helper that builds them. This file is the generated source, committed
// as it is: it was made once by a script that wrote one enum member per id and one .Entry<Id>(Variable(&items[i])) call per
// index, in declaration order. The ids are 1 to 256; each source is one element of items.


enum class Chain256 : uint16 {
	item000 = 1,
	item001 = 2,
	item002 = 3,
	item003 = 4,
	item004 = 5,
	item005 = 6,
	item006 = 7,
	item007 = 8,
	item008 = 9,
	item009 = 10,
	item010 = 11,
	item011 = 12,
	item012 = 13,
	item013 = 14,
	item014 = 15,
	item015 = 16,
	item016 = 17,
	item017 = 18,
	item018 = 19,
	item019 = 20,
	item020 = 21,
	item021 = 22,
	item022 = 23,
	item023 = 24,
	item024 = 25,
	item025 = 26,
	item026 = 27,
	item027 = 28,
	item028 = 29,
	item029 = 30,
	item030 = 31,
	item031 = 32,
	item032 = 33,
	item033 = 34,
	item034 = 35,
	item035 = 36,
	item036 = 37,
	item037 = 38,
	item038 = 39,
	item039 = 40,
	item040 = 41,
	item041 = 42,
	item042 = 43,
	item043 = 44,
	item044 = 45,
	item045 = 46,
	item046 = 47,
	item047 = 48,
	item048 = 49,
	item049 = 50,
	item050 = 51,
	item051 = 52,
	item052 = 53,
	item053 = 54,
	item054 = 55,
	item055 = 56,
	item056 = 57,
	item057 = 58,
	item058 = 59,
	item059 = 60,
	item060 = 61,
	item061 = 62,
	item062 = 63,
	item063 = 64,
	item064 = 65,
	item065 = 66,
	item066 = 67,
	item067 = 68,
	item068 = 69,
	item069 = 70,
	item070 = 71,
	item071 = 72,
	item072 = 73,
	item073 = 74,
	item074 = 75,
	item075 = 76,
	item076 = 77,
	item077 = 78,
	item078 = 79,
	item079 = 80,
	item080 = 81,
	item081 = 82,
	item082 = 83,
	item083 = 84,
	item084 = 85,
	item085 = 86,
	item086 = 87,
	item087 = 88,
	item088 = 89,
	item089 = 90,
	item090 = 91,
	item091 = 92,
	item092 = 93,
	item093 = 94,
	item094 = 95,
	item095 = 96,
	item096 = 97,
	item097 = 98,
	item098 = 99,
	item099 = 100,
	item100 = 101,
	item101 = 102,
	item102 = 103,
	item103 = 104,
	item104 = 105,
	item105 = 106,
	item106 = 107,
	item107 = 108,
	item108 = 109,
	item109 = 110,
	item110 = 111,
	item111 = 112,
	item112 = 113,
	item113 = 114,
	item114 = 115,
	item115 = 116,
	item116 = 117,
	item117 = 118,
	item118 = 119,
	item119 = 120,
	item120 = 121,
	item121 = 122,
	item122 = 123,
	item123 = 124,
	item124 = 125,
	item125 = 126,
	item126 = 127,
	item127 = 128,
	item128 = 129,
	item129 = 130,
	item130 = 131,
	item131 = 132,
	item132 = 133,
	item133 = 134,
	item134 = 135,
	item135 = 136,
	item136 = 137,
	item137 = 138,
	item138 = 139,
	item139 = 140,
	item140 = 141,
	item141 = 142,
	item142 = 143,
	item143 = 144,
	item144 = 145,
	item145 = 146,
	item146 = 147,
	item147 = 148,
	item148 = 149,
	item149 = 150,
	item150 = 151,
	item151 = 152,
	item152 = 153,
	item153 = 154,
	item154 = 155,
	item155 = 156,
	item156 = 157,
	item157 = 158,
	item158 = 159,
	item159 = 160,
	item160 = 161,
	item161 = 162,
	item162 = 163,
	item163 = 164,
	item164 = 165,
	item165 = 166,
	item166 = 167,
	item167 = 168,
	item168 = 169,
	item169 = 170,
	item170 = 171,
	item171 = 172,
	item172 = 173,
	item173 = 174,
	item174 = 175,
	item175 = 176,
	item176 = 177,
	item177 = 178,
	item178 = 179,
	item179 = 180,
	item180 = 181,
	item181 = 182,
	item182 = 183,
	item183 = 184,
	item184 = 185,
	item185 = 186,
	item186 = 187,
	item187 = 188,
	item188 = 189,
	item189 = 190,
	item190 = 191,
	item191 = 192,
	item192 = 193,
	item193 = 194,
	item194 = 195,
	item195 = 196,
	item196 = 197,
	item197 = 198,
	item198 = 199,
	item199 = 200,
	item200 = 201,
	item201 = 202,
	item202 = 203,
	item203 = 204,
	item204 = 205,
	item205 = 206,
	item206 = 207,
	item207 = 208,
	item208 = 209,
	item209 = 210,
	item210 = 211,
	item211 = 212,
	item212 = 213,
	item213 = 214,
	item214 = 215,
	item215 = 216,
	item216 = 217,
	item217 = 218,
	item218 = 219,
	item219 = 220,
	item220 = 221,
	item221 = 222,
	item222 = 223,
	item223 = 224,
	item224 = 225,
	item225 = 226,
	item226 = 227,
	item227 = 228,
	item228 = 229,
	item229 = 230,
	item230 = 231,
	item231 = 232,
	item232 = 233,
	item233 = 234,
	item234 = 235,
	item235 = 236,
	item236 = 237,
	item237 = 238,
	item238 = 239,
	item239 = 240,
	item240 = 241,
	item241 = 242,
	item242 = 243,
	item243 = 244,
	item244 = 245,
	item245 = 246,
	item246 = 247,
	item247 = 248,
	item248 = 249,
	item249 = 250,
	item250 = 251,
	item251 = 252,
	item252 = 253,
	item253 = 254,
	item254 = 255,
	item255 = 256,
};


uint8 items[256] = {};


using Map = RegisterMap<+[] {
	return RegisterMapBuilder()
		.Entry<Chain256::item000>(Variable(&items[0]))
		.Entry<Chain256::item001>(Variable(&items[1]))
		.Entry<Chain256::item002>(Variable(&items[2]))
		.Entry<Chain256::item003>(Variable(&items[3]))
		.Entry<Chain256::item004>(Variable(&items[4]))
		.Entry<Chain256::item005>(Variable(&items[5]))
		.Entry<Chain256::item006>(Variable(&items[6]))
		.Entry<Chain256::item007>(Variable(&items[7]))
		.Entry<Chain256::item008>(Variable(&items[8]))
		.Entry<Chain256::item009>(Variable(&items[9]))
		.Entry<Chain256::item010>(Variable(&items[10]))
		.Entry<Chain256::item011>(Variable(&items[11]))
		.Entry<Chain256::item012>(Variable(&items[12]))
		.Entry<Chain256::item013>(Variable(&items[13]))
		.Entry<Chain256::item014>(Variable(&items[14]))
		.Entry<Chain256::item015>(Variable(&items[15]))
		.Entry<Chain256::item016>(Variable(&items[16]))
		.Entry<Chain256::item017>(Variable(&items[17]))
		.Entry<Chain256::item018>(Variable(&items[18]))
		.Entry<Chain256::item019>(Variable(&items[19]))
		.Entry<Chain256::item020>(Variable(&items[20]))
		.Entry<Chain256::item021>(Variable(&items[21]))
		.Entry<Chain256::item022>(Variable(&items[22]))
		.Entry<Chain256::item023>(Variable(&items[23]))
		.Entry<Chain256::item024>(Variable(&items[24]))
		.Entry<Chain256::item025>(Variable(&items[25]))
		.Entry<Chain256::item026>(Variable(&items[26]))
		.Entry<Chain256::item027>(Variable(&items[27]))
		.Entry<Chain256::item028>(Variable(&items[28]))
		.Entry<Chain256::item029>(Variable(&items[29]))
		.Entry<Chain256::item030>(Variable(&items[30]))
		.Entry<Chain256::item031>(Variable(&items[31]))
		.Entry<Chain256::item032>(Variable(&items[32]))
		.Entry<Chain256::item033>(Variable(&items[33]))
		.Entry<Chain256::item034>(Variable(&items[34]))
		.Entry<Chain256::item035>(Variable(&items[35]))
		.Entry<Chain256::item036>(Variable(&items[36]))
		.Entry<Chain256::item037>(Variable(&items[37]))
		.Entry<Chain256::item038>(Variable(&items[38]))
		.Entry<Chain256::item039>(Variable(&items[39]))
		.Entry<Chain256::item040>(Variable(&items[40]))
		.Entry<Chain256::item041>(Variable(&items[41]))
		.Entry<Chain256::item042>(Variable(&items[42]))
		.Entry<Chain256::item043>(Variable(&items[43]))
		.Entry<Chain256::item044>(Variable(&items[44]))
		.Entry<Chain256::item045>(Variable(&items[45]))
		.Entry<Chain256::item046>(Variable(&items[46]))
		.Entry<Chain256::item047>(Variable(&items[47]))
		.Entry<Chain256::item048>(Variable(&items[48]))
		.Entry<Chain256::item049>(Variable(&items[49]))
		.Entry<Chain256::item050>(Variable(&items[50]))
		.Entry<Chain256::item051>(Variable(&items[51]))
		.Entry<Chain256::item052>(Variable(&items[52]))
		.Entry<Chain256::item053>(Variable(&items[53]))
		.Entry<Chain256::item054>(Variable(&items[54]))
		.Entry<Chain256::item055>(Variable(&items[55]))
		.Entry<Chain256::item056>(Variable(&items[56]))
		.Entry<Chain256::item057>(Variable(&items[57]))
		.Entry<Chain256::item058>(Variable(&items[58]))
		.Entry<Chain256::item059>(Variable(&items[59]))
		.Entry<Chain256::item060>(Variable(&items[60]))
		.Entry<Chain256::item061>(Variable(&items[61]))
		.Entry<Chain256::item062>(Variable(&items[62]))
		.Entry<Chain256::item063>(Variable(&items[63]))
		.Entry<Chain256::item064>(Variable(&items[64]))
		.Entry<Chain256::item065>(Variable(&items[65]))
		.Entry<Chain256::item066>(Variable(&items[66]))
		.Entry<Chain256::item067>(Variable(&items[67]))
		.Entry<Chain256::item068>(Variable(&items[68]))
		.Entry<Chain256::item069>(Variable(&items[69]))
		.Entry<Chain256::item070>(Variable(&items[70]))
		.Entry<Chain256::item071>(Variable(&items[71]))
		.Entry<Chain256::item072>(Variable(&items[72]))
		.Entry<Chain256::item073>(Variable(&items[73]))
		.Entry<Chain256::item074>(Variable(&items[74]))
		.Entry<Chain256::item075>(Variable(&items[75]))
		.Entry<Chain256::item076>(Variable(&items[76]))
		.Entry<Chain256::item077>(Variable(&items[77]))
		.Entry<Chain256::item078>(Variable(&items[78]))
		.Entry<Chain256::item079>(Variable(&items[79]))
		.Entry<Chain256::item080>(Variable(&items[80]))
		.Entry<Chain256::item081>(Variable(&items[81]))
		.Entry<Chain256::item082>(Variable(&items[82]))
		.Entry<Chain256::item083>(Variable(&items[83]))
		.Entry<Chain256::item084>(Variable(&items[84]))
		.Entry<Chain256::item085>(Variable(&items[85]))
		.Entry<Chain256::item086>(Variable(&items[86]))
		.Entry<Chain256::item087>(Variable(&items[87]))
		.Entry<Chain256::item088>(Variable(&items[88]))
		.Entry<Chain256::item089>(Variable(&items[89]))
		.Entry<Chain256::item090>(Variable(&items[90]))
		.Entry<Chain256::item091>(Variable(&items[91]))
		.Entry<Chain256::item092>(Variable(&items[92]))
		.Entry<Chain256::item093>(Variable(&items[93]))
		.Entry<Chain256::item094>(Variable(&items[94]))
		.Entry<Chain256::item095>(Variable(&items[95]))
		.Entry<Chain256::item096>(Variable(&items[96]))
		.Entry<Chain256::item097>(Variable(&items[97]))
		.Entry<Chain256::item098>(Variable(&items[98]))
		.Entry<Chain256::item099>(Variable(&items[99]))
		.Entry<Chain256::item100>(Variable(&items[100]))
		.Entry<Chain256::item101>(Variable(&items[101]))
		.Entry<Chain256::item102>(Variable(&items[102]))
		.Entry<Chain256::item103>(Variable(&items[103]))
		.Entry<Chain256::item104>(Variable(&items[104]))
		.Entry<Chain256::item105>(Variable(&items[105]))
		.Entry<Chain256::item106>(Variable(&items[106]))
		.Entry<Chain256::item107>(Variable(&items[107]))
		.Entry<Chain256::item108>(Variable(&items[108]))
		.Entry<Chain256::item109>(Variable(&items[109]))
		.Entry<Chain256::item110>(Variable(&items[110]))
		.Entry<Chain256::item111>(Variable(&items[111]))
		.Entry<Chain256::item112>(Variable(&items[112]))
		.Entry<Chain256::item113>(Variable(&items[113]))
		.Entry<Chain256::item114>(Variable(&items[114]))
		.Entry<Chain256::item115>(Variable(&items[115]))
		.Entry<Chain256::item116>(Variable(&items[116]))
		.Entry<Chain256::item117>(Variable(&items[117]))
		.Entry<Chain256::item118>(Variable(&items[118]))
		.Entry<Chain256::item119>(Variable(&items[119]))
		.Entry<Chain256::item120>(Variable(&items[120]))
		.Entry<Chain256::item121>(Variable(&items[121]))
		.Entry<Chain256::item122>(Variable(&items[122]))
		.Entry<Chain256::item123>(Variable(&items[123]))
		.Entry<Chain256::item124>(Variable(&items[124]))
		.Entry<Chain256::item125>(Variable(&items[125]))
		.Entry<Chain256::item126>(Variable(&items[126]))
		.Entry<Chain256::item127>(Variable(&items[127]))
		.Entry<Chain256::item128>(Variable(&items[128]))
		.Entry<Chain256::item129>(Variable(&items[129]))
		.Entry<Chain256::item130>(Variable(&items[130]))
		.Entry<Chain256::item131>(Variable(&items[131]))
		.Entry<Chain256::item132>(Variable(&items[132]))
		.Entry<Chain256::item133>(Variable(&items[133]))
		.Entry<Chain256::item134>(Variable(&items[134]))
		.Entry<Chain256::item135>(Variable(&items[135]))
		.Entry<Chain256::item136>(Variable(&items[136]))
		.Entry<Chain256::item137>(Variable(&items[137]))
		.Entry<Chain256::item138>(Variable(&items[138]))
		.Entry<Chain256::item139>(Variable(&items[139]))
		.Entry<Chain256::item140>(Variable(&items[140]))
		.Entry<Chain256::item141>(Variable(&items[141]))
		.Entry<Chain256::item142>(Variable(&items[142]))
		.Entry<Chain256::item143>(Variable(&items[143]))
		.Entry<Chain256::item144>(Variable(&items[144]))
		.Entry<Chain256::item145>(Variable(&items[145]))
		.Entry<Chain256::item146>(Variable(&items[146]))
		.Entry<Chain256::item147>(Variable(&items[147]))
		.Entry<Chain256::item148>(Variable(&items[148]))
		.Entry<Chain256::item149>(Variable(&items[149]))
		.Entry<Chain256::item150>(Variable(&items[150]))
		.Entry<Chain256::item151>(Variable(&items[151]))
		.Entry<Chain256::item152>(Variable(&items[152]))
		.Entry<Chain256::item153>(Variable(&items[153]))
		.Entry<Chain256::item154>(Variable(&items[154]))
		.Entry<Chain256::item155>(Variable(&items[155]))
		.Entry<Chain256::item156>(Variable(&items[156]))
		.Entry<Chain256::item157>(Variable(&items[157]))
		.Entry<Chain256::item158>(Variable(&items[158]))
		.Entry<Chain256::item159>(Variable(&items[159]))
		.Entry<Chain256::item160>(Variable(&items[160]))
		.Entry<Chain256::item161>(Variable(&items[161]))
		.Entry<Chain256::item162>(Variable(&items[162]))
		.Entry<Chain256::item163>(Variable(&items[163]))
		.Entry<Chain256::item164>(Variable(&items[164]))
		.Entry<Chain256::item165>(Variable(&items[165]))
		.Entry<Chain256::item166>(Variable(&items[166]))
		.Entry<Chain256::item167>(Variable(&items[167]))
		.Entry<Chain256::item168>(Variable(&items[168]))
		.Entry<Chain256::item169>(Variable(&items[169]))
		.Entry<Chain256::item170>(Variable(&items[170]))
		.Entry<Chain256::item171>(Variable(&items[171]))
		.Entry<Chain256::item172>(Variable(&items[172]))
		.Entry<Chain256::item173>(Variable(&items[173]))
		.Entry<Chain256::item174>(Variable(&items[174]))
		.Entry<Chain256::item175>(Variable(&items[175]))
		.Entry<Chain256::item176>(Variable(&items[176]))
		.Entry<Chain256::item177>(Variable(&items[177]))
		.Entry<Chain256::item178>(Variable(&items[178]))
		.Entry<Chain256::item179>(Variable(&items[179]))
		.Entry<Chain256::item180>(Variable(&items[180]))
		.Entry<Chain256::item181>(Variable(&items[181]))
		.Entry<Chain256::item182>(Variable(&items[182]))
		.Entry<Chain256::item183>(Variable(&items[183]))
		.Entry<Chain256::item184>(Variable(&items[184]))
		.Entry<Chain256::item185>(Variable(&items[185]))
		.Entry<Chain256::item186>(Variable(&items[186]))
		.Entry<Chain256::item187>(Variable(&items[187]))
		.Entry<Chain256::item188>(Variable(&items[188]))
		.Entry<Chain256::item189>(Variable(&items[189]))
		.Entry<Chain256::item190>(Variable(&items[190]))
		.Entry<Chain256::item191>(Variable(&items[191]))
		.Entry<Chain256::item192>(Variable(&items[192]))
		.Entry<Chain256::item193>(Variable(&items[193]))
		.Entry<Chain256::item194>(Variable(&items[194]))
		.Entry<Chain256::item195>(Variable(&items[195]))
		.Entry<Chain256::item196>(Variable(&items[196]))
		.Entry<Chain256::item197>(Variable(&items[197]))
		.Entry<Chain256::item198>(Variable(&items[198]))
		.Entry<Chain256::item199>(Variable(&items[199]))
		.Entry<Chain256::item200>(Variable(&items[200]))
		.Entry<Chain256::item201>(Variable(&items[201]))
		.Entry<Chain256::item202>(Variable(&items[202]))
		.Entry<Chain256::item203>(Variable(&items[203]))
		.Entry<Chain256::item204>(Variable(&items[204]))
		.Entry<Chain256::item205>(Variable(&items[205]))
		.Entry<Chain256::item206>(Variable(&items[206]))
		.Entry<Chain256::item207>(Variable(&items[207]))
		.Entry<Chain256::item208>(Variable(&items[208]))
		.Entry<Chain256::item209>(Variable(&items[209]))
		.Entry<Chain256::item210>(Variable(&items[210]))
		.Entry<Chain256::item211>(Variable(&items[211]))
		.Entry<Chain256::item212>(Variable(&items[212]))
		.Entry<Chain256::item213>(Variable(&items[213]))
		.Entry<Chain256::item214>(Variable(&items[214]))
		.Entry<Chain256::item215>(Variable(&items[215]))
		.Entry<Chain256::item216>(Variable(&items[216]))
		.Entry<Chain256::item217>(Variable(&items[217]))
		.Entry<Chain256::item218>(Variable(&items[218]))
		.Entry<Chain256::item219>(Variable(&items[219]))
		.Entry<Chain256::item220>(Variable(&items[220]))
		.Entry<Chain256::item221>(Variable(&items[221]))
		.Entry<Chain256::item222>(Variable(&items[222]))
		.Entry<Chain256::item223>(Variable(&items[223]))
		.Entry<Chain256::item224>(Variable(&items[224]))
		.Entry<Chain256::item225>(Variable(&items[225]))
		.Entry<Chain256::item226>(Variable(&items[226]))
		.Entry<Chain256::item227>(Variable(&items[227]))
		.Entry<Chain256::item228>(Variable(&items[228]))
		.Entry<Chain256::item229>(Variable(&items[229]))
		.Entry<Chain256::item230>(Variable(&items[230]))
		.Entry<Chain256::item231>(Variable(&items[231]))
		.Entry<Chain256::item232>(Variable(&items[232]))
		.Entry<Chain256::item233>(Variable(&items[233]))
		.Entry<Chain256::item234>(Variable(&items[234]))
		.Entry<Chain256::item235>(Variable(&items[235]))
		.Entry<Chain256::item236>(Variable(&items[236]))
		.Entry<Chain256::item237>(Variable(&items[237]))
		.Entry<Chain256::item238>(Variable(&items[238]))
		.Entry<Chain256::item239>(Variable(&items[239]))
		.Entry<Chain256::item240>(Variable(&items[240]))
		.Entry<Chain256::item241>(Variable(&items[241]))
		.Entry<Chain256::item242>(Variable(&items[242]))
		.Entry<Chain256::item243>(Variable(&items[243]))
		.Entry<Chain256::item244>(Variable(&items[244]))
		.Entry<Chain256::item245>(Variable(&items[245]))
		.Entry<Chain256::item246>(Variable(&items[246]))
		.Entry<Chain256::item247>(Variable(&items[247]))
		.Entry<Chain256::item248>(Variable(&items[248]))
		.Entry<Chain256::item249>(Variable(&items[249]))
		.Entry<Chain256::item250>(Variable(&items[250]))
		.Entry<Chain256::item251>(Variable(&items[251]))
		.Entry<Chain256::item252>(Variable(&items[252]))
		.Entry<Chain256::item253>(Variable(&items[253]))
		.Entry<Chain256::item254>(Variable(&items[254]))
		.Entry<Chain256::item255>(Variable(&items[255]));
}>;


static_assert(Map::count == 256);


int main() {
	SimCheck(Map::IndexOf(static_cast<uint16>(Chain256::item000)) == 0);
	SimCheck(Map::IndexOf(static_cast<uint16>(Chain256::item128)) == 128);
	SimCheck(Map::IndexOf(static_cast<uint16>(Chain256::item255)) == 255);
	SimCheck(Map::IndexOf(0x0000) == Map::count);

	items[255] = 0x5A;
	std::array<uint8, 1> out{};
	SimCheck(Map::ReadBytes<ByteOrder::big>(static_cast<uint16>(Chain256::item255), 0, out) == ResultStatus::ok);
	SimCheck(out[0] == 0x5A);

	std::printf("register map 256-entry chain: %d failed checks\n", simFailures);
	return simFailures;
}
