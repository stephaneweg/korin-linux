//
// n3ds/n3ds_jit_x64.cpp -- le recompilateur de l'ARM11 vers x86-64 (Korin PC), comme n3ds_jit.cpp le fait vers A64 : les
// memes blocs (le meme decodage, n3ds_jit_front.h), le meme temps (un bloc de n instructions retire n des ticks a son
// entree et ne part pas s'il n'y tient pas), les memes sorties (tout cas lent sort AVANT l'instruction, l'interprete la
// fait), le meme cache et les memes liens entre blocs. Ce qui change :
//
//   * x86-64 n'a pas assez de registres pour garder ceux de l'invite : ils restent dans Arm11 (r[]), lus et ecrits par
//     des operandes en memoire. rbx = l'Arm11, rbp = la table des pages, r13 = les ticks ; eax pour les drapeaux,
//     ecx edx esi edi r8-r11 r14 de travail ;
//   * les drapeaux de l'invite vivent dans r15d, au format de LAHF / SETO : N bit 15 (SF), Z bit 14 (ZF), C bit 8 (CF,
//     au sens d'ARM : pas d'emprunt apres une soustraction, d'ou un CMC), V bit 0. Une condition les rend a l'hote
//     (MOV AL, ADD AL 0x7F pour OF, SAHF) et saute par le Jcc qui convient ; HI et LS en deux sauts ;
//   * le VFP scalaire par SSE, MXCSR reglee comme le FPSCR a l'entree (arrondi ; FZ : FTZ et DAZ). Ce que SSE fait
//     autrement qu'ARM sort vers l'interprete avant l'instruction : un resultat NaN (NaN par defaut, propagation), une
//     comparaison non ordonnee, une conversion vers un entier hors de portee. Les bits cumulatifs du FPSCR peuvent
//     differer de l'interprete en mode FZ (SSE leve PE quand FTZ met a zero, et pas DE) : aucun jeu ne les lit.
//
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include "n3ds/n3ds_arm.h"

#if defined(__x86_64__)
#include "n3ds/n3ds_jit_front.h"

namespace n3ds {

#define OFF(f) ((s32) __builtin_offsetof (Arm11, f))

enum { CODE_SIZE = 64 << 20, MAX_BLOCKS = 1 << 18, HASH = 1 << 17, FAST_BITS = 16, PEND_MAX = 1 << 18 };

struct FastEntry { u32 key, pad; u8 *code; };
struct Block { u32 key; u32 n; u8 *code; Block *next; bool interp; };
struct Pend { u32 key; u8 *site; int next; };

struct Jit
{
	u8 *buf; u32 size, pos, base;
	void (*enter) (Arm11 *, u8 *code, s64 ticks);
	u8 *exitKey, *lookup;
	Block *blocks; int nBlocks;
	Block *hash[HASH];
	FastEntry *fast;
	Pend *pend; int nPend; int pendHash[1 << 12];
	u8 *codePage;				// [1 << 17] un bit par page de l'invite qui a du code traduit
	u64 flushes, compiled;
	u32 interpOps[256][2];
};

// ---- l'assembleur ------------------------------------------------------------------------------------------------------
enum { RAX = 0, RCX, RDX, RBX, RSP, RBP, RSI, RDI, R8, R9, R10, R11, R12, R13, R14, R15 };
// (les registres du recompilateur)
enum { XS = RBX, XPT = RBP, XTK = R13, FL = R15, KEY = RSI, TGT = RDI, TA = RDX, TB = R8, CR = R9, PG = R10, PO = R11, TC = R14 };
enum { CO = 0, CNO, CB, CAE, CE, CNE, CBE, CA, CS, CNS, CP, CNP, CL, CGE, CLE, CG };	// les conditions de x86

// un operande : un registre (base < 0 : reg) ou [base + index + disp]
struct M { int reg, base, index; s32 disp; int scale; };
static inline M R_ (int r) { M m = { r, -1, -1, 0, 0 }; return m; }
static inline M Mb (int base, s32 disp) { M m = { -1, base, -1, disp, 0 }; return m; }
static inline M Mbi (int base, int index, s32 disp = 0, int scale = 0) { M m = { -1, base, index, disp, scale }; return m; }

struct Asm
{
	u8 *p;
	void b (u32 v) { *p++ = (u8) v; }
	void d32 (u32 v) { memcpy (p, &v, 4); p += 4; }
	void d64 (u64 v) { memcpy (p, &v, 8); p += 8; }
	// prefixe, REX, code, ModRM (+ SIB, deplacement) ; byteReg : un registre de 8 bits (spl..dil veulent un REX)
	void op (int pre, bool w, const char *code, int n, int reg, const M &m, bool byteReg = false)
	{
		if (pre) b ((u32) pre);
		const int rm = m.reg >= 0 ? m.reg : m.base, x = m.index >= 0 ? m.index : 0;
		u32 rex = 0x40 | (w ? 8 : 0) | (reg & 8 ? 4 : 0) | (x & 8 ? 2 : 0) | (rm & 8 ? 1 : 0);
		if (rex != 0x40 || (byteReg && ((reg >= 4 && reg < 8) || (m.reg >= 4 && m.reg < 8)))) b (rex);
		for (int i = 0; i < n; i++) b ((u8) code[i]);
		const int r3 = reg & 7;
		if (m.reg >= 0) { b (0xC0 | r3 << 3 | (m.reg & 7)); return; }
		int mod = m.disp == 0 && (m.base & 7) != 5 ? 0 : (m.disp >= -128 && m.disp < 128 ? 1 : 2);
		if (m.index >= 0)
		{
			b ((u32) (mod << 6 | r3 << 3 | 4));
			b ((u32) (m.scale << 6 | (m.index & 7) << 3 | (m.base & 7)));
		}
		else
		{
			b ((u32) (mod << 6 | r3 << 3 | (m.base & 7)));
			if ((m.base & 7) == 4) b (0x24);
		}
		if (mod == 1) b ((u32) (u8) (s8) m.disp); else if (mod == 2) d32 ((u32) m.disp);
	}
	void op1 (u8 c, int reg, const M &m, bool w = false, int pre = 0) { const char k[1] = { (char) c }; op (pre, w, k, 1, reg, m); }
	void op2 (u8 c, int reg, const M &m, bool w = false, int pre = 0) { const char k[2] = { 0x0F, (char) c }; op (pre, w, k, 2, reg, m); }

	// ---- entiers (32 bits sauf w)
	void mov (int d, const M &s) { op1 (0x8B, d, s); }			// d <- s
	void mov (const M &d, int s) { op1 (0x89, s, d); }			// d <- s
	void movr (int d, int s) { if (d != s) op1 (0x8B, d, R_ (s)); }
	void movq (int d, int s) { op1 (0x8B, d, R_ (s), true); }
	void movq (int d, const M &s) { op1 (0x8B, d, s, true); }
	void movq (const M &d, int s) { op1 (0x89, s, d, true); }
	void movi (int d, u32 v) { if (!v) { op1 (0x33, d, R_ (d)); return; } if (d & 8) b (0x41); b (0xB8 + (d & 7)); d32 (v); }	// (xor : les drapeaux changent)
	void movik (int d, u32 v) { if (d & 8) b (0x41); b (0xB8 + (d & 7)); d32 (v); }	// (sans toucher aux drapeaux)
	void movi (const M &d, u32 v) { op1 (0xC7, 0, d); d32 (v); }
	void movi64 (int d, u64 v) { b (0x48 | (d & 8 ? 1 : 0)); b (0xB8 + (d & 7)); d64 (v); }
	// add or adc sbb and sub xor cmp : 0 1 2 3 4 5 6 7
	void alu (int k, int d, const M &s) { op1 ((u8) (k * 8 + 3), d, s); }
	void alu (int k, const M &d, int s) { op1 ((u8) (k * 8 + 1), s, d); }
	void alui (int k, const M &d, u32 v)
	{
		if ((s32) v >= -128 && (s32) v < 128) { op1 (0x83, k, d); b (v & 0xFF); }
		else { op1 (0x81, k, d); d32 (v); }
	}
	void aluq (int k, int d, const M &s) { op1 ((u8) (k * 8 + 3), d, s, true); }
	void aluiq (int k, int d, s32 v)
	{
		if (v >= -128 && v < 128) { op1 (0x83, k, R_ (d), true); b ((u32) v & 0xFF); }
		else { op1 (0x81, k, R_ (d), true); d32 ((u32) v); }
	}
	enum { ADD = 0, OR = 1, ADC = 2, SBB = 3, AND = 4, SUB = 5, XOR = 6, CMP = 7 };
	// shl shr sar ror rcr : 4 5 7 1 3
	void shi (int k, int d, int n, bool w = false) { if (n == 1) op1 (0xD1, k, R_ (d), w); else { op1 (0xC1, k, R_ (d), w); b ((u32) n); } }
	void shcl (int k, int d, bool w = false) { op1 (0xD3, k, R_ (d), w); }
	enum { ROR = 1, RCR = 3, SHL = 4, SHR = 5, SAR = 7 };
	void test (int a, int c, bool w = false) { op1 (0x85, c, R_ (a), w); }
	void testi (int a, u32 v) { op1 (0xF7, 0, R_ (a)); d32 (v); }
	void notr (int d) { op1 (0xF7, 2, R_ (d)); }
	void imul (int d, const M &s, bool w = false) { op2 (0xAF, d, s, w); }
	void movzx8 (int d, const M &s) { op ((int) 0, false, "\x0F\xB6", 2, d, s, true); }
	void movzx16 (int d, const M &s) { op2 (0xB7, d, s); }
	void movsx8 (int d, const M &s) { op ((int) 0, false, "\x0F\xBE", 2, d, s, true); }
	void movsx16 (int d, const M &s) { op2 (0xBF, d, s); }
	void movsxd (int d, const M &s) { op1 (0x63, d, s, true); }
	void st8 (const M &d, int s) { op (0, false, "\x88", 1, s, d, true); }
	void st16 (const M &d, int s) { op1 (0x89, s, d, false, 0x66); }
	void bsr (int d, const M &s) { op2 (0xBD, d, s); }
	void bswap (int d) { if (d & 8) b (0x41); b (0x0F); b (0xC8 + (d & 7)); }
	void cmov (int cc, int d, const M &s) { op2 ((u8) (0x40 + cc), d, s); }
	void setcc2 (int cc, int d)
	{
		if (d >= 4) b (0x40 | (d & 8 ? 1 : 0));
		b (0x0F); b ((u32) (0x90 + cc)); b ((u32) (0xC0 | (d & 7)));
	}
	void bti (const M &d, int bit) { op2 (0xBA, 4, d); b ((u32) bit); }
	void lea (int d, const M &s) { op1 (0x8D, d, s); }
	void lahf () { b (0x9F); }
	void sahf () { b (0x9E); }
	void cmc () { b (0xF5); }
	void ret () { b (0xC3); }
	void push (int r) { if (r & 8) b (0x41); b (0x50 + (r & 7)); }
	void pop (int r) { if (r & 8) b (0x41); b (0x58 + (r & 7)); }
	// ---- sauts (rel32 : retouches par patch)
	u8 *jmp () { b (0xE9); u8 *at = p; d32 (0); return at; }
	u8 *jcc (int cc) { b (0x0F); b ((u32) (0x80 + cc)); u8 *at = p; d32 (0); return at; }
	void jmpTo (u8 *to) { patch (jmp (), to); }
	void jccTo (int cc, u8 *to) { patch (jcc (cc), to); }
	void jmpm (const M &m) { op1 (0xFF, 4, m); }
	void jmpr (int r) { op1 (0xFF, 4, R_ (r)); }
	static void patch (u8 *at, u8 *to) { const s32 d = (s32) (to - (at + 4)); memcpy (at, &d, 4); }
	// ---- SSE (xmm0-xmm3)
	void sse (int pre, u8 c, int x, const M &m, bool w = false) { op2 (c, x, m, w, pre); }
	void movss (int x, const M &m, bool dbl) { sse (dbl ? 0xF2 : 0xF3, 0x10, x, m); }
	void movss (const M &m, int x, bool dbl) { sse (dbl ? 0xF2 : 0xF3, 0x11, x, m); }
	void fop (u8 c, int x, int y, bool dbl) { sse (dbl ? 0xF2 : 0xF3, c, x, R_ (y)); }	// 58 add 59 mul 5C sub 5E div 51 sqrt 5A cvt
	void ucomi (int x, int y, bool dbl, bool signal) { sse (dbl ? 0x66 : 0, signal ? 0x2F : 0x2E, x, R_ (y)); }
	void movdx (int x, int r, bool q) { sse (0x66, 0x6E, x, R_ (r), q); }		// xmm <- r
	void movdr (int r, int x, bool q) { sse (0x66, 0x7E, x, R_ (r), q); }		// r <- xmm
	void ldmxcsr (const M &m) { op2 (0xAE, 2, m); }
	void stmxcsr (const M &m) { op2 (0xAE, 3, m); }
};

// ---- la traduction -----------------------------------------------------------------------------------------------------
struct Gen
{
	Arm11 *c; Jit *j;
	Asm a;
	Ins ins[MAX_INS]; int n;
	bool thumb;
	struct Stub { u8 *from[4]; int nFrom; int k; } stubs[MAX_INS * 2]; int nStubs;
	u8 *undo;

	static M G (int g) { return Mb (XS, OFF (r) + g * 4); }
	static M S_ (u32 s) { return Mb (XS, OFF (vfp) + (s32) s * 4); }
	u32 keyOf (u32 pc) const { return pc | (thumb ? 1u : 0u); }
	void ld (int reg, int g, u32 pcv) { if (g == 15) a.movik (reg, pcv); else a.mov (reg, G (g)); }

	void refund (int k) { const int left = n - k - 1; if (left) a.aluiq (Asm::ADD, XTK, left); }
	void exitTo (u32 key, int k);
	void exitReg (int k, bool interwork)					// TGT = l'adresse
	{
		refund (k);
		a.movr (KEY, TGT);
		if (interwork)
		{
			a.testi (TGT, 1);
			u8 *odd = a.jcc (CNE);
			a.alui (Asm::AND, R_ (KEY), ~3u);
			Asm::patch (odd, a.p);
		}
		else if (thumb) a.alui (Asm::OR, R_ (KEY), 1);
		else a.alui (Asm::AND, R_ (KEY), ~3u);
		a.jmpTo (c->traceTo ? j->exitKey : j->lookup);		// (essais : chaque bloc repasse par jitRun)
	}
	// le cas lent : avant l'instruction k, pour l'interprete
	void slow (int k, u8 *site)
	{
		if (nStubs) { Stub &s = stubs[nStubs - 1]; if (s.k == k && s.nFrom < 4) { s.from[s.nFrom++] = site; return; } }
		Stub &t = stubs[nStubs++];
		t.k = k; t.nFrom = 1; t.from[0] = site;
	}
	void emitStubs ()
	{
		for (int i = 0; i < nStubs; i++)
		{
			const Stub &s = stubs[i];
			for (int f = 0; f < s.nFrom; f++) Asm::patch (s.from[f], a.p);
			a.aluiq (Asm::ADD, XTK, n - s.k);
			a.movi (Mb (XS, OFF (forceStep)), 1);
			a.movik (KEY, keyOf (ins[s.k].addr));
			a.jmpTo (j->exitKey);
		}
		Asm::patch (undo, a.p);
		a.aluiq (Asm::ADD, XTK, n);
		a.movik (KEY, keyOf (ins[0].addr));
		a.jmpTo (j->exitKey);
	}

	// ---- les drapeaux
	// la condition rendue a l'hote ; les sauts (vers la fin de l'instruction) quand elle est fausse
	int condSkip (int cond, u8 **site)
	{
		a.mov (RAX, R_ (FL));
		a.b (0x04); a.b (0x7F);						// add al, 0x7F : OF = V
		a.sahf ();
		switch (cond)
		{
		case 0: site[0] = a.jcc (CNE); return 1;
		case 1: site[0] = a.jcc (CE); return 1;
		case 2: site[0] = a.jcc (CAE); return 1;			// (CF est C d'ARM : saute si C = 0)
		case 3: site[0] = a.jcc (CB); return 1;
		case 4: site[0] = a.jcc (CNS); return 1;
		case 5: site[0] = a.jcc (CS); return 1;
		case 6: site[0] = a.jcc (CNO); return 1;
		case 7: site[0] = a.jcc (CO); return 1;
		case 8: site[0] = a.jcc (CAE); site[1] = a.jcc (CE); return 2;	// HI : C et pas Z
		case 9: { u8 *go = a.jcc (CAE); site[0] = a.jcc (CNE); Asm::patch (go, a.p); return 1; }	// LS : pas C ou Z
		case 10: site[0] = a.jcc (CL); return 1;
		case 11: site[0] = a.jcc (CGE); return 1;
		case 12: site[0] = a.jcc (CLE); return 1;
		default: site[0] = a.jcc (CG); return 1;
		}
	}
	// apres une addition ou une soustraction (sub : C = pas d'emprunt) : N Z C V
	void capArith (bool sub)
	{
		if (sub) a.cmc ();
		a.lahf ();
		a.setcc2 (CO, RAX);
		a.op2 (0xB7, FL, R_ (RAX));					// movzx r15d, ax
	}
	// N et Z de res ; C de CR (carryKnown) ou de la constante, sinon garde ; V garde
	void capNZ (int res, bool w, u8 live, bool carryKnown, int carryConst, u8 defs)
	{
		const bool newC = (live & F_C) && (defs & F_C);
		a.test (res, res, w);
		a.lahf ();
		a.alui (Asm::AND, R_ (RAX), 0xC000);
		a.alui (Asm::AND, R_ (FL), ~0xC000u);
		a.alu (Asm::OR, FL, R_ (RAX));
		if (newC)
		{
			if (carryKnown) { a.alui (Asm::AND, R_ (FL), ~0x100u); a.shi (Asm::SHL, CR, 8); a.alu (Asm::OR, FL, R_ (CR)); }
			else if (carryConst == 1) a.alui (Asm::OR, R_ (FL), 0x100);
			else a.alui (Asm::AND, R_ (FL), ~0x100u);
		}
	}
	// FL <- NZCV d'un mot au format d'ARM (31-28) ; detruit RAX, RCX
	void flagsFromArm (int src)
	{
		a.movr (RAX, src);
		a.movr (FL, RAX); a.shi (Asm::SHR, FL, 16); a.alui (Asm::AND, R_ (FL), 0xC000);
		a.movr (RCX, RAX); a.shi (Asm::SHR, RCX, 21); a.alui (Asm::AND, R_ (RCX), 0x100); a.alu (Asm::OR, FL, R_ (RCX));
		a.movr (RCX, RAX); a.shi (Asm::SHR, RCX, 28); a.alui (Asm::AND, R_ (RCX), 1); a.alu (Asm::OR, FL, R_ (RCX));
	}

	// ---- la memoire : PG = la page de l'hote, PO = le decalage
	void pageOf (int addr, int k)
	{
		a.movr (PG, addr);
		a.shi (Asm::SHR, PG, PAGE_BITS);
		a.movq (PG, Mbi (XPT, PG, 0, 3));					// mov r10, [rbp + r10 * 8]
		a.test (PG, PG, true);
		slow (k, a.jcc (CE));
		a.movr (PO, addr);
		a.alui (Asm::AND, R_ (PO), PAGE_SIZE - 1);
	}
	M at () const { return Mbi (PG, PO); }
	void load (int addr, int d, int size, bool sgn, int k)
	{
		pageOf (addr, k);
		if (size == 4) a.mov (d, at ());
		else if (size == 2) { if (sgn) a.movsx16 (d, at ()); else a.movzx16 (d, at ()); }
		else { if (sgn) a.movsx8 (d, at ()); else a.movzx8 (d, at ()); }
	}
	void store (int addr, int v, int size, int k)
	{
		pageOf (addr, k);
		if (size == 4) a.mov (at (), v);
		else if (size == 2) a.st16 (at (), v);
		else a.st8 (at (), v);
	}

	// ---- l'operande 2 : une constante (imm) ou TB ; la retenue du decaleur -> CR (0 ou 1)
	struct Op2 { bool imm; u32 v; };
	void oldC (int d) { a.movr (d, FL); a.shi (Asm::SHR, d, 8); a.alui (Asm::AND, R_ (d), 1); }
	Op2 operand2 (const Ins &in, bool wantCarry, bool &carryKnown, int &carryConst)
	{
		const u32 op = in.op;
		carryKnown = false; carryConst = -1;
		Op2 o = { false, 0 };
		if (op & 0x02000000)
		{
			const int rot = (int) ((op >> 8) & 15) * 2;
			o.imm = true; o.v = ror32 (op & 0xFF, rot);
			if (rot) carryConst = (int) (o.v >> 31);
			return o;
		}
		const int rm = (int) op & 15, type = (int) (op >> 5) & 3;
		if (op & 0x10)
		{
			const int rs = (int) (op >> 8) & 15;
			ld (TB, rm, in.pcv);
			if (rs == 15) a.movik (RCX, in.pcv & 0xFF); else a.movzx8 (RCX, G (rs));
			switch (type)
			{
			case 0: case 1: case 2:
			{
				// en 64 bits : la retenue tombe dans le bit 32 (LSL) ou le bit 0 (LSR, ASR, apres un decalage de 1)
				const int K = type == 2 ? 32 : 33;
				a.movik (R11, (u32) K); a.alui (Asm::CMP, R_ (RCX), (u32) K); a.cmov (CA, RCX, R_ (R11));
				if (type == 2) a.movsxd (TB, R_ (TB));			// (TB : 64 bits, zero au-dessus apres un mov 32 bits)
				if (type == 0) a.shcl (Asm::SHL, TB, true);
				else { a.shi (Asm::SHL, TB, 1, true); a.shcl (type == 1 ? Asm::SHR : Asm::SAR, TB, true); }
				if (wantCarry)
				{
					a.movq (CR, TB);
					if (type == 0) a.shi (Asm::SHR, CR, 32, true);
					a.alui (Asm::AND, R_ (CR), 1);
				}
				if (type != 0) a.shi (Asm::SHR, TB, 1, true);
				break;
			}
			default:
				a.shcl (Asm::ROR, TB);
				if (wantCarry) { a.movr (CR, TB); a.shi (Asm::SHR, CR, 31); }
				break;
			}
			if (wantCarry)
			{
				oldC (R11);
				a.test (RCX, RCX);
				a.cmov (CE, CR, R_ (R11));
				carryKnown = true;
			}
			return o;
		}
		int amt = (int) (op >> 7) & 31;
		ld (TB, rm, in.pcv);
		switch (type)
		{
		case 0:
			if (!amt) return o;
			a.shi (Asm::SHL, TB, amt);
			break;
		case 1:
			if (!amt) { if (wantCarry) { a.movr (CR, TB); a.shi (Asm::SHR, CR, 31); carryKnown = true; } o.imm = true; o.v = 0; return o; }
			a.shi (Asm::SHR, TB, amt);
			break;
		case 2:
			if (!amt) { if (wantCarry) { a.movr (CR, TB); a.shi (Asm::SHR, CR, 31); carryKnown = true; } a.shi (Asm::SAR, TB, 31); return o; }
			a.shi (Asm::SAR, TB, amt);
			break;
		default:
			if (!amt)
			{
				a.bti (R_ (FL), 8);
				a.shi (Asm::RCR, TB, 1);
				if (wantCarry) { a.setcc2 (CB, CR); a.movzx8 (CR, R_ (CR)); carryKnown = true; }
				return o;
			}
			a.shi (Asm::ROR, TB, amt);
			break;
		}
		if (wantCarry) { a.setcc2 (CB, CR); a.movzx8 (CR, R_ (CR)); carryKnown = true; }
		return o;
	}
	// TB <- l'operande, une constante comprise
	void inTB (const Op2 &o) { if (o.imm) a.movik (TB, o.v); }

	bool genDP (int k)
	{
		Ins &in = ins[k];
		const u32 op = in.op;
		const int opc = (int) (op >> 21) & 15, rn = (int) (op >> 16) & 15, rdg = (int) (op >> 12) & 15;
		const bool S = op & 0x00100000;
		const u8 need = S ? in.flagsNeed : 0;
		const bool logical = opc < 2 || opc == 8 || opc == 9 || opc >= 12;
		bool carryKnown; int carryConst;
		const bool wantC = logical && S && (need & F_C);
		const Op2 b = operand2 (in, wantC, carryKnown, carryConst);
		if (opc != 13 && opc != 15) ld (TA, rn, in.pcv);
		const bool setF = S && need;
		int res = TA;
		auto alu = [&] (int kind) { if (b.imm) a.alui (kind, R_ (TA), b.v); else a.alu (kind, TA, R_ (TB)); };
		switch (opc)
		{
		case 0: case 8: alu (Asm::AND); break;
		case 1: case 9: alu (Asm::XOR); break;
		case 2: case 10: alu (Asm::SUB); if (setF) capArith (true); break;
		case 3: inTB (b); a.alu (Asm::SUB, TB, R_ (TA)); res = TB; if (setF) capArith (true); break;
		case 4: case 11: alu (Asm::ADD); if (setF) capArith (false); break;
		case 5: a.bti (R_ (FL), 8); alu (Asm::ADC); if (setF) capArith (false); break;
		case 6: a.bti (R_ (FL), 8); a.cmc (); alu (Asm::SBB); if (setF) capArith (true); break;
		case 7: inTB (b); a.bti (R_ (FL), 8); a.cmc (); a.alu (Asm::SBB, TB, R_ (TA)); res = TB; if (setF) capArith (true); break;
		case 12: alu (Asm::OR); break;
		case 13: inTB (b); res = TB; break;
		case 14: if (b.imm) a.alui (Asm::AND, R_ (TA), ~b.v); else { a.notr (TB); a.alu (Asm::AND, TA, R_ (TB)); } break;
		default: inTB (b); a.notr (TB); res = TB; break;
		}
		if (setF && logical) capNZ (res, false, in.liveAfter, carryKnown, carryConst, in.flagsDef);
		if (opc >= 8 && opc <= 11) return true;
		if (rdg == 15) { a.movr (TGT, res); exitReg (k, false); return true; }
		a.mov (G (rdg), res);
		return true;
	}

	bool genMul (int k)
	{
		Ins &in = ins[k];
		const u32 op = in.op;
		const int rdg = (int) (op >> 16) & 15, rn = (int) (op >> 12) & 15, rs = (int) (op >> 8) & 15, rm = (int) op & 15;
		if (rdg == 15) return false;
		ld (TA, rm, in.pcv); ld (TB, rs, in.pcv);
		a.imul (TA, R_ (TB));
		if (op & 0x00200000) { ld (TB, rn, in.pcv); a.alu (Asm::ADD, TA, R_ (TB)); }
		if ((op & 0x00100000) && in.flagsNeed) capNZ (TA, false, in.liveAfter, false, -1, F_N | F_Z);
		a.mov (G (rdg), TA);
		return true;
	}

	bool genMull (int k)
	{
		Ins &in = ins[k];
		const u32 op = in.op;
		const int hi = (int) (op >> 16) & 15, lo = (int) (op >> 12) & 15, rs = (int) (op >> 8) & 15, rm = (int) op & 15;
		if (hi == 15 || lo == 15 || hi == lo) return false;
		const bool sgn = op & 0x00400000;
		ld (TA, rm, in.pcv); ld (TB, rs, in.pcv);
		if (sgn) { a.movsxd (TA, R_ (TA)); a.movsxd (TB, R_ (TB)); }
		a.imul (TA, R_ (TB), true);
		if (op & 0x00200000)
		{
			a.mov (TB, G (lo)); a.mov (TC, G (hi));
			a.shi (Asm::SHL, TC, 32, true); a.aluq (Asm::OR, TB, R_ (TC));
			a.aluq (Asm::ADD, TA, R_ (TB));
		}
		if ((op & 0x00100000) && in.flagsNeed) capNZ (TA, true, in.liveAfter, false, -1, F_N | F_Z);
		a.mov (G (lo), TA);
		a.shi (Asm::SHR, TA, 32, true);
		a.mov (G (hi), TA);
		return true;
	}

	// l'adresse : TC = base +/- decalage ; rend le registre de l'adresse (TC, ou RCX = la base pour un post-indexe)
	int address (const Ins &in, bool P, bool U, int offReg, u32 offImm, int rn)
	{
		ld (RCX, rn, in.pcv);
		if (offReg >= 0) { a.movr (TC, RCX); a.alu (U ? Asm::ADD : Asm::SUB, TC, R_ (offReg)); }
		else if (offImm) a.lea (TC, Mb (RCX, U ? (s32) offImm : -(s32) offImm));
		else a.movr (TC, RCX);
		return P ? TC : RCX;
	}

	bool genLdst (int k)
	{
		Ins &in = ins[k];
		const u32 op = in.op;
		const bool I = op & 0x02000000, P = op & 0x01000000, U = op & 0x00800000, B = op & 0x00400000, W = op & 0x00200000, L = op & 0x00100000;
		const int rn = (int) (op >> 16) & 15, rdg = (int) (op >> 12) & 15;
		const bool wb = W || !P;
		if (wb && rn == 15) return false;
		int offReg = -1; u32 offImm = 0;
		if (I)
		{
			bool ck; int cc;
			Ins tmp = in; tmp.op = op & ~0x02000010u;
			const Op2 o = operand2 (tmp, false, ck, cc);
			if (o.imm) offImm = o.v; else offReg = TB;
		}
		else offImm = op & 0xFFF;
		const int addr = address (in, P, U, offReg, offImm, rn);
		if (L)
		{
			const int d = rdg == 15 ? TGT : TA;
			load (addr, d, B ? 1 : 4, false, k);
			if (wb && rn != rdg) a.mov (G (rn), TC);
			if (rdg == 15) { exitReg (k, true); return true; }
			a.mov (G (rdg), TA);
		}
		else
		{
			ld (TA, rdg, in.pcv);
			store (addr, TA, B ? 1 : 4, k);
			if (wb) a.mov (G (rn), TC);
		}
		return true;
	}

	bool genLdstH (int k)
	{
		Ins &in = ins[k];
		const u32 op = in.op;
		const bool P = op & 0x01000000, U = op & 0x00800000, W = op & 0x00200000, L = op & 0x00100000;
		const int rn = (int) (op >> 16) & 15, rdg = (int) (op >> 12) & 15, sh = (int) (op >> 5) & 3;
		const bool wb = W || !P;
		if (wb && rn == 15) return false;
		if (!L && sh != 1) return false;
		int offReg = -1; u32 offImm = 0;
		if (op & 0x00400000) offImm = ((op >> 4) & 0xF0) | (op & 0xF);
		else { ld (TB, (int) op & 15, in.pcv); offReg = TB; }
		const int addr = address (in, P, U, offReg, offImm, rn);
		if (L)
		{
			const int d = rdg == 15 ? TGT : TA;
			if (sh == 1) load (addr, d, 2, false, k);
			else if (sh == 2) load (addr, d, 1, true, k);
			else load (addr, d, 2, true, k);
			if (wb && rn != rdg) a.mov (G (rn), TC);
			if (rdg == 15) { exitReg (k, true); return true; }
			a.mov (G (rdg), TA);
		}
		else
		{
			ld (TA, rdg, in.pcv);
			store (addr, TA, 2, k);
			if (wb) a.mov (G (rn), TC);
		}
		return true;
	}

	// LDRD, STRD, sur une seule page
	void within (int k, u32 bytes)
	{
		a.lea (TB, Mb (PO, (s32) bytes - 1));
		a.testi (TB, PAGE_SIZE);
		slow (k, a.jcc (CNE));
	}
	bool genLdrd (int k)
	{
		Ins &in = ins[k];
		const u32 op = in.op;
		const bool P = op & 0x01000000, U = op & 0x00800000, W = op & 0x00200000, ldd = !(op & 0x20);
		const int rn = (int) (op >> 16) & 15, rdg = (int) (op >> 12) & 15;
		const bool wb = W || !P;
		if (wb && (rn == 15 || rn == rdg || rn == rdg + 1)) return false;
		int offReg = -1; u32 offImm = 0;
		if (op & 0x00400000) offImm = ((op >> 4) & 0xF0) | (op & 0xF);
		else { ld (TB, (int) op & 15, in.pcv); offReg = TB; }
		const int addr = address (in, P, U, offReg, offImm, rn);
		pageOf (addr, k);
		within (k, 8);
		if (ldd)
		{
			a.movq (TA, at ());
			a.mov (G (rdg), TA);
			a.shi (Asm::SHR, TA, 32, true);
			a.mov (G (rdg + 1), TA);
		}
		else
		{
			a.mov (TA, G (rdg)); a.mov (TB, G (rdg + 1));
			a.shi (Asm::SHL, TB, 32, true); a.aluq (Asm::OR, TA, R_ (TB));
			a.movq (at (), TA);
		}
		if (wb) a.mov (G (rn), TC);
		return true;
	}

	bool genBlock (int k)
	{
		Ins &in = ins[k];
		const u32 op = in.op;
		const bool P = op & 0x01000000, U = op & 0x00800000, W = op & 0x00200000, L = op & 0x00100000;
		const int rn = (int) (op >> 16) & 15;
		const u32 list = op & 0xFFFF;
		const u32 bytes = (u32) __builtin_popcount (list) * 4;
		a.mov (RCX, G (rn));
		if (U) { if (P) a.lea (TC, Mb (RCX, 4)); else a.movr (TC, RCX); }
		else a.lea (TC, Mb (RCX, -(s32) (bytes - (P ? 0 : 4))));
		pageOf (TC, k);
		within (k, bytes);
		a.aluq (Asm::ADD, PG, R_ (PO));
		int i = 0;
		for (int g = 0; g < 16; g++)
		{
			if (!(list >> g & 1)) continue;
			const M m = Mb (PG, i * 4);
			if (L)
			{
				if (g == 15) a.mov (TGT, m);
				else if (g == rn) a.mov (TB, m);
				else { a.mov (TA, m); a.mov (G (g), TA); }
			}
			else
			{
				if (g == 15) a.movi (m, in.pcv);
				else if (g == rn)
				{
					if (W && i) { a.lea (TA, Mb (RCX, U ? (s32) bytes : -(s32) bytes)); a.mov (m, TA); }
					else a.mov (m, RCX);
				}
				else { a.mov (TA, G (g)); a.mov (m, TA); }
			}
			i++;
		}
		if (L && (list >> rn & 1)) a.mov (G (rn), TB);
		else if (W) { a.lea (TA, Mb (RCX, U ? (s32) bytes : -(s32) bytes)); a.mov (G (rn), TA); }
		if (L && (list & 0x8000)) exitReg (k, true);
		return true;
	}

	bool genB (int k)
	{
		Ins &in = ins[k];
		if (in.link) a.movi (G (14), thumb ? (in.addr + 2) | 1 : in.addr + 4);
		exitTo (in.target | (in.toThumb || (thumb && !in.toArm) ? 1 : 0), k);
		return true;
	}

	bool genBX (int k)
	{
		Ins &in = ins[k];
		ld (TGT, (int) in.op & 15, in.pcv);
		if (in.link) a.movi (G (14), thumb ? (in.addr + 2) | 1 : in.addr + 4);
		exitReg (k, true);
		return true;
	}

	bool genExt (int k)
	{
		Ins &in = ins[k];
		const u32 op = in.op, f = op >> 20 & 7;
		const int rn = (int) (op >> 16) & 15, rdg = (int) (op >> 12) & 15, rot = (int) (op >> 10 & 3) * 8;
		if (rdg == 15) return false;
		ld (TA, (int) op & 15, in.pcv);
		if (rot) a.shi (Asm::ROR, TA, rot);
		switch (f)
		{
		case 2: a.movsx8 (TA, R_ (TA)); break;
		case 3: a.movsx16 (TA, R_ (TA)); break;
		case 6: a.movzx8 (TA, R_ (TA)); break;
		case 7: a.movzx16 (TA, R_ (TA)); break;
		default: return false;
		}
		if (rn != 15) a.alu (Asm::ADD, TA, G (rn));
		a.mov (G (rdg), TA);
		return true;
	}

	bool genRev (int k)
	{
		Ins &in = ins[k];
		const u32 op = in.op, f = op >> 20 & 0x1F, sub = op >> 5 & 7;
		const int rdg = (int) (op >> 12) & 15;
		if (rdg == 15) return false;
		ld (TA, (int) op & 15, in.pcv);
		a.bswap (TA);
		if (f == 0x0B && sub == 5) a.shi (Asm::ROR, TA, 16);		// REV16
		else if (f != 0x0B) a.shi (Asm::SAR, TA, 16);			// REVSH
		a.mov (G (rdg), TA);
		return true;
	}

	bool genClz (int k)
	{
		Ins &in = ins[k];
		const int rdg = (int) (in.op >> 12) & 15;
		if (rdg == 15) return false;
		ld (TB, (int) in.op & 15, in.pcv);
		a.bsr (TA, R_ (TB));
		a.movik (TB, 0xFFFFFFFFu);
		a.cmov (CE, TA, R_ (TB));
		a.op1 (0xF7, 3, R_ (TA));					// neg
		a.alui (Asm::ADD, R_ (TA), 31);
		a.mov (G (rdg), TA);
		return true;
	}

	bool genLdrex (int k)
	{
		Ins &in = ins[k];
		const int rn = (int) (in.op >> 16) & 15, rdg = (int) (in.op >> 12) & 15;
		if (rn == 15 || rdg == 15) return false;
		a.mov (TC, G (rn));
		load (TC, TA, 4, false, k);
		a.movi (Mb (XS, OFF (exclOn)), 1);
		a.movr (TB, TC); a.alui (Asm::AND, R_ (TB), ~15u); a.mov (Mb (XS, OFF (exclAddr)), TB);
		a.movq (Mb (XS, OFF (exclVal)), TA);				// (TA : le haut a zero)
		a.mov (G (rdg), TA);
		return true;
	}

	bool genStrex (int k)
	{
		Ins &in = ins[k];
		const int rn = (int) (in.op >> 16) & 15, rdg = (int) (in.op >> 12) & 15, rm = (int) in.op & 15;
		if (rn == 15 || rdg == 15 || rm == 15) return false;
		a.mov (TC, G (rn));
		pageOf (TC, k);
		a.alui (Asm::CMP, Mb (XS, OFF (exclOn)), 0);
		u8 *f1 = a.jcc (CE);
		a.movr (TB, TC); a.alui (Asm::AND, R_ (TB), ~15u);
		a.alu (Asm::CMP, TB, Mb (XS, OFF (exclAddr)));
		u8 *f2 = a.jcc (CNE);
		a.mov (TA, at ());
		a.alu (Asm::CMP, TA, Mb (XS, OFF (exclVal)));
		u8 *f3 = a.jcc (CNE);
		a.mov (TA, G (rm));
		a.mov (at (), TA);
		a.movi (Mb (XS, OFF (exclOn)), 0);
		a.movi (G (rdg), 0);
		u8 *done = a.jmp ();
		Asm::patch (f1, a.p); Asm::patch (f2, a.p); Asm::patch (f3, a.p);
		a.movi (Mb (XS, OFF (exclOn)), 0);
		a.movi (G (rdg), 1);
		Asm::patch (done, a.p);
		return true;
	}

	// ---- le VFP scalaire : xmm0-xmm2 ; un NaN, une comparaison non ordonnee, un entier hors de portee : l'interprete
	void nanSlow (int x, bool dbl, int k) { a.ucomi (x, x, dbl, false); slow (k, a.jcc (CP)); }
	void fneg (int x, bool dbl)
	{
		a.movdr (TB, x, dbl);
		if (dbl) { a.op2 (0xBA, 7, R_ (TB), true); a.b (63); }	// btc r8, 63
		else a.alui (Asm::XOR, R_ (TB), 0x80000000u);
		a.movdx (x, TB, dbl);
	}
	bool genVData (int k)
	{
		Ins &in = ins[k];
		const u32 op = in.op;
		const bool dbl = op & 0x100;
		const u32 D = op >> 22 & 1, N = op >> 7 & 1, Mb_ = op >> 5 & 1, opc1 = op >> 20 & 0xB, s = op >> 6 & 1;
		const u32 rd4 = op >> 12 & 15, rn4 = op >> 16 & 15, rm4 = op & 15;
		const u32 vd = dbl ? rd4 * 2 : rd4 * 2 + D, vn = dbl ? rn4 * 2 : rn4 * 2 + N, vm = dbl ? rm4 * 2 : rm4 * 2 + Mb_;
		enum : u8 { FADD = 0x58, FMUL = 0x59, FSUB = 0x5C, FDIV = 0x5E, FSQRT = 0x51 };
		if (opc1 != 0xB)
		{
			const u32 w = opc1 << 1 | s;
			a.movss (1, S_ (vn), dbl); a.movss (2, S_ (vm), dbl);
			if (w <= 3)
			{
				a.movss (0, S_ (vd), dbl);
				a.fop (FMUL, 1, 2, dbl);
				if (w == 1 || w == 3) fneg (1, dbl);
				if (w == 2 || w == 3) fneg (0, dbl);
				a.fop (FADD, 0, 1, dbl);
			}
			else
			{
				switch (w)
				{
				case 4: case 5: a.fop (FMUL, 1, 2, dbl); break;
				case 6: a.fop (FADD, 1, 2, dbl); break;
				case 7: a.fop (FSUB, 1, 2, dbl); break;
				default: a.fop (FDIV, 1, 2, dbl); break;
				}
				nanSlow (1, dbl, k);
				if (w == 5) fneg (1, dbl);
				a.movss (S_ (vd), 1, dbl);
				return true;
			}
			nanSlow (0, dbl, k);
			a.movss (S_ (vd), 0, dbl);
			return true;
		}
		switch (rn4)
		{
		case 0: case 1:
		{
			const u32 kind = rn4 << 1 | N;
			if (kind == 0)							// VMOV : les mots tels quels
			{
				if (dbl) { a.movq (TA, S_ (vm)); a.movq (S_ (vd), TA); }
				else { a.mov (TA, S_ (vm)); a.mov (S_ (vd), TA); }
				return true;
			}
			if (kind == 3)
			{
				a.movss (1, S_ (vm), dbl);
				a.fop (FSQRT, 0, 1, dbl);
				nanSlow (0, dbl, k);
				a.movss (S_ (vd), 0, dbl);
				return true;
			}
			// VABS, VNEG : le bit de signe
			if (dbl)
			{
				a.movq (TA, S_ (vm));
				a.op2 (0xBA, kind == 1 ? 6 : 7, R_ (TA), true); a.b (63);	// btr / btc rdx, 63
				a.movq (S_ (vd), TA);
			}
			else
			{
				a.mov (TA, S_ (vm));
				if (kind == 1) a.alui (Asm::AND, R_ (TA), 0x7FFFFFFF); else a.alui (Asm::XOR, R_ (TA), 0x80000000u);
				a.mov (S_ (vd), TA);
			}
			return true;
		}
		case 4: case 5:								// VCMP, VCMPE : NZCV du FPSCR
			a.movss (0, S_ (vd), dbl);
			if (rn4 == 4) a.movss (1, S_ (vm), dbl);
			else a.op2 (0x57, 1, R_ (1));					// xorps xmm1, xmm1 : +0
			a.ucomi (0, 1, dbl, N);
			slow (k, a.jcc (CP));
			a.setcc2 (CB, TA); a.setcc2 (CE, TB);
			a.movzx8 (TA, R_ (TA)); a.movzx8 (TB, R_ (TB));
			a.mov (RCX, Mb (XS, OFF (fpscr)));
			a.alui (Asm::AND, R_ (RCX), 0x0FFFFFFF);
			a.movr (TC, TA); a.shi (Asm::SHL, TC, 31); a.alu (Asm::OR, RCX, R_ (TC));	// N
			a.shi (Asm::SHL, TB, 30); a.alu (Asm::OR, RCX, R_ (TB));			// Z
			a.alui (Asm::XOR, R_ (TA), 1); a.shi (Asm::SHL, TA, 29); a.alu (Asm::OR, RCX, R_ (TA));	// C
			a.mov (Mb (XS, OFF (fpscr)), RCX);
			return true;
		case 7:
			if (dbl) { a.movss (1, S_ (vm), true); nanSlow (1, true, k); a.fop (0x5A, 0, 1, true); a.movss (S_ (rd4 * 2 + D), 0, false); }
			else { a.movss (1, S_ (vm), false); nanSlow (1, false, k); a.fop (0x5A, 0, 1, false); a.movss (S_ (rd4 * 2), 0, true); }
			return true;
		case 8:
			a.mov (TA, S_ (rm4 * 2 + Mb_));					// (mov 32 bits : le haut a zero)
			a.sse (dbl ? 0xF2 : 0xF3, 0x2A, 0, R_ (TA), !N);		// cvtsi2ss/sd xmm0, edx (signe) ou rdx (non signe)
			a.movss (S_ (vd), 0, dbl);
			return true;
		case 12: case 13:
		{
			a.movss (1, S_ (vm), dbl);
			a.sse (dbl ? 0xF2 : 0xF3, N ? 0x2C : 0x2D, TA, R_ (1), true);	// cvttss2si / cvtss2si rdx, xmm1
			if (rn4 == 13) a.movsxd (TB, R_ (TA)); else a.movr (TB, TA);
			a.aluq (Asm::CMP, TB, R_ (TA));
			slow (k, a.jcc (CNE));
			a.mov (S_ (rd4 * 2 + D), TA);
			return true;
		}
		}
		return false;
	}

	bool genVLS (int k)
	{
		Ins &in = ins[k];
		const u32 op = in.op, imm = (op & 0xFF) * 4;
		const bool U = op & 0x00800000, L = op & 0x00100000, dbl = op & 0x100;
		const int rn = (int) (op >> 16) & 15;
		const u32 vd = op >> 12 & 15, sd = vd * 2 + (op >> 22 & 1);
		if (rn == 15) a.movik (TC, in.pcv & ~3u); else a.mov (TC, G (rn));
		if (imm) a.lea (TC, Mb (TC, U ? (s32) imm : -(s32) imm));
		if (!dbl)
		{
			if (L) { load (TC, TA, 4, false, k); a.mov (S_ (sd), TA); }
			else { a.mov (TA, S_ (sd)); store (TC, TA, 4, k); }
			return true;
		}
		pageOf (TC, k);
		within (k, 8);
		if (L) { a.movq (TA, at ()); a.movq (S_ (vd * 2), TA); }
		else { a.movq (TA, S_ (vd * 2)); a.movq (at (), TA); }
		return true;
	}

	bool genVLM (int k)
	{
		Ins &in = ins[k];
		const u32 op = in.op, imm = op & 0xFF;
		const bool P = op & 0x01000000, U = op & 0x00800000, W = op & 0x00200000, L = op & 0x00100000, dbl = op & 0x100;
		const int rn = (int) (op >> 16) & 15;
		const u32 vd = op >> 12 & 15, first = dbl ? vd * 2 : vd * 2 + (op >> 22 & 1), bytes = imm * 4;
		if (first + imm > 32) return false;
		a.mov (RCX, G (rn));
		if (P) a.lea (TC, Mb (RCX, -(s32) bytes)); else a.movr (TC, RCX);
		pageOf (TC, k);
		within (k, bytes);
		a.aluq (Asm::ADD, PG, R_ (PO));
		for (u32 i = 0; i < imm; i++)
		{
			if (L) { a.mov (TA, Mb (PG, (s32) i * 4)); a.mov (S_ (first + i), TA); }
			else { a.mov (TA, S_ (first + i)); a.mov (Mb (PG, (s32) i * 4), TA); }
		}
		if (W) { a.lea (TA, Mb (RCX, U ? (s32) bytes : -(s32) bytes)); a.mov (G (rn), TA); }
		return true;
	}

	bool genOne (int k)
	{
		Ins &in = ins[k];
		const u32 op = in.op;
		switch (in.kind)
		{
		case K_DP: return genDP (k);
		case K_MUL: return genMul (k);
		case K_MULL: return genMull (k);
		case K_LDST: return genLdst (k);
		case K_LDSTH: return genLdstH (k);
		case K_LDRD: return genLdrd (k);
		case K_BLOCK: return genBlock (k);
		case K_B: case K_TBRANCH: case K_THUMB_BL: return genB (k);
		case K_BX: return genBX (k);
		case K_CLZ: return genClz (k);
		case K_NOP: return true;
		case K_EXT: return genExt (k);
		case K_REV: return genRev (k);
		case K_TLS: a.mov (TA, Mb (XS, OFF (tls))); a.mov (G (op >> 12 & 15), TA); return true;
		case K_LDREX: return genLdrex (k);
		case K_STREX: return genStrex (k);
		case K_VDATA: return genVData (k);
		case K_VMOV:
		{
			const u32 s = (op >> 16 & 15) * 2 + (op >> 7 & 1);
			const int rt = (int) (op >> 12) & 15;
			if (op & 0x00100000) { a.mov (TA, S_ (s)); a.mov (G (rt), TA); } else { a.mov (TA, G (rt)); a.mov (S_ (s), TA); }
			return true;
		}
		case K_VMOV2:
		{
			const u32 s = (op & 0x100) ? (op & 15) * 2 : (op & 15) * 2 + (op >> 5 & 1);
			const int rt = (int) (op >> 12) & 15, rt2 = (int) (op >> 16) & 15;
			if (s + 2 > 32) return false;
			if (op & 0x00100000) { a.mov (TA, S_ (s)); a.mov (TB, S_ (s + 1)); a.mov (G (rt), TA); a.mov (G (rt2), TB); }
			else { a.mov (TA, G (rt)); a.mov (TB, G (rt2)); a.mov (S_ (s), TA); a.mov (S_ (s + 1), TB); }
			return true;
		}
		case K_VMRS:
			a.mov (TA, Mb (XS, OFF (fpscr)));
			flagsFromArm (TA);
			return true;
		case K_VLS: return genVLS (k);
		case K_VLM: return genVLM (k);
		default: return false;
		}
	}
};

// ---- le cache ----------------------------------------------------------------------------------------------------------
static inline void pendInit (Jit *j) { j->nPend = 0; memset (j->pendHash, 0xFF, sizeof j->pendHash); }

static void flushAll (Jit *j)
{
	j->flushes++;
	memset (j->hash, 0, sizeof j->hash);
	for (int i = 0; i < (1 << FAST_BITS); i++) { j->fast[i].key = 0xFFFFFFFF; j->fast[i].code = 0; }
	memset (j->codePage, 0, 1 << 17);
	j->nBlocks = 0;
	j->pos = j->base;
	pendInit (j);
}

static inline u32 hashOf (u32 key) { return (key >> 1 ^ key >> 17) & (HASH - 1); }
static Block *find (Jit *j, u32 key)
{
	for (Block *b = j->hash[hashOf (key)]; b; b = b->next) if (b->key == key) return b;
	return 0;
}

void Gen::exitTo (u32 key, int k)
{
	refund (k);
	if (c->traceTo) { a.movik (KEY, key); a.jmpTo (j->exitKey); return; }
	Block *t = find (j, key);
	if (t && !t->interp) { a.jmpTo (t->code); return; }
	a.movik (KEY, key);
	u8 *site = a.jmp ();
	Asm::patch (site, j->lookup);
	if (!t && j->nPend < PEND_MAX)
	{
		Pend &p = j->pend[j->nPend];
		const u32 h = (key >> 1) & 4095;
		p.key = key; p.site = site; p.next = j->pendHash[h]; j->pendHash[h] = j->nPend++;
	}
}

static Block *newBlock (Jit *j, u32 key, u32 n, u8 *code, bool itp)
{
	Block *b = &j->blocks[j->nBlocks++];
	b->key = key; b->n = n; b->code = code; b->interp = itp;
	Block **slot = &j->hash[hashOf (key)];
	b->next = *slot; *slot = b;
	return b;
}

static Block *compile (Arm11 &c, u32 key)
{
	Jit *j = c.jit;
	const u32 pc = key & ~1u;
	const bool thumb = key & 1;
	j->compiled++;
	if (j->nBlocks >= MAX_BLOCKS - 1 || j->size - j->pos < 131072) flushAll (j);
	static Gen g;
	g.c = &c; g.j = j; g.thumb = thumb; g.nStubs = 0;
	g.n = decode (c, pc, thumb, g.ins);
	if (!g.n) return newBlock (j, key, 1, 0, true);
	// (essais, avec la trace : des blocs de N3DS_JIT_MAX instructions au plus, 1 par defaut, chacun par jitRun)
	static int maxIns = getenv ("N3DS_JIT_MAX") ? atoi (getenv ("N3DS_JIT_MAX")) : 1;
	if (c.traceTo && g.n > maxIns)
	{
		g.n = maxIns;
		u8 live = FALL;
		for (int k = g.n - 1; k >= 0; k--)
		{
			Ins &in = g.ins[k];
			in.flagsNeed = in.flagsDef & live; in.liveAfter = live;
			if (in.cond < 14 && (in.kind == K_B || in.kind == K_TBRANCH)) live = FALL;
			else live = in.cond < 14 ? (u8) (in.flagsUse | live) : (u8) (in.flagsUse | (live & ~in.flagsDef));
		}
	}
	if (g.ins[0].kind == K_INTERP)
	{
		u32 h = (g.ins[0].raw * 2654435761u) >> 24;
		j->interpOps[h][0] = g.ins[0].raw; j->interpOps[h][1]++;
		return newBlock (j, key, 1, 0, true);
	}
	u8 *start = j->buf + j->pos;
	Asm &a = g.a;
	a.p = start;
	a.aluiq (Asm::SUB, XTK, g.n);
	g.undo = a.jcc (CS);
	bool ended = false;
	for (int k = 0; k < g.n && !ended; k++)
	{
		Ins &in = g.ins[k];
		u8 *skip[2]; int nSkip = in.cond < 14 ? g.condSkip (in.cond, skip) : 0;
		bool exits;
		if (in.kind == K_THUMB_BL)
		{
			a.movi (Gen::G (14), (in.addr + 4) | 1);
			g.exitTo (in.target | (in.toArm ? 0 : 1), k);
			exits = true;
		}
		else if (g.genOne (k)) exits = in.ends;
		else
		{
			// pas traduit, malgre son genre : l'interprete
			g.refund (k - 1);
			a.movi (Mb (XS, OFF (forceStep)), 1);
			a.movik (KEY, g.keyOf (in.addr));
			a.jmpTo (j->exitKey);
			exits = true;
		}
		if (nSkip) for (int s = 0; s < nSkip; s++) Asm::patch (skip[s], a.p);
		else if (exits) ended = true;
	}
	if (!ended)
	{
		const Ins &last = g.ins[g.n - 1];
		g.exitTo (g.keyOf (last.addr + (thumb ? 2 : 4)), g.n - 1);
	}
	g.emitStubs ();
	j->pos = (u32) (a.p - j->buf);
	Block *b = newBlock (j, key, (u32) g.n, start, false);
	for (u32 p = pc >> PAGE_BITS; p <= (g.ins[g.n - 1].addr + 1) >> PAGE_BITS; p++) j->codePage[p >> 3] |= (u8) (1 << (p & 7));
	FastEntry &fe = j->fast[(key >> 1) & ((1 << FAST_BITS) - 1)];
	fe.key = key; fe.code = start;
	// les sorties qui attendaient ce bloc y vont tout droit
	const u32 h = (key >> 1) & 4095;
	int *link = &j->pendHash[h];
	while (*link >= 0)
	{
		Pend &p = j->pend[*link];
		if (p.key == key) { Asm::patch (p.site, start); *link = p.next; }
		else link = &p.next;
	}
	return b;
}

void Arm11::jitInit ()
{
	Jit *j = (Jit *) calloc (1, sizeof (Jit));
	void *code = mmap (0, CODE_SIZE, PROT_READ | PROT_WRITE | PROT_EXEC, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
	if (!j || code == MAP_FAILED) { free (j); noJit = true; return; }
	j->buf = (u8 *) code; j->size = CODE_SIZE;
	j->blocks = (Block *) malloc (sizeof (Block) * MAX_BLOCKS);
	j->fast = (FastEntry *) malloc (sizeof (FastEntry) << FAST_BITS);
	j->pend = (Pend *) malloc (sizeof (Pend) * PEND_MAX);
	j->codePage = (u8 *) calloc (1, 1 << 17);
	jit = j;
	fast = j->fast;
	Asm a; a.p = j->buf;
	Gen g; g.j = j;
	// l'entree : (Arm11 * rdi, code rsi, ticks rdx) ; [rsp] : la MXCSR de l'hote, [rsp + 4] : de travail
	u8 *enter = a.p;
	a.push (RBX); a.push (RBP); a.push (R12); a.push (R13); a.push (R14); a.push (R15);
	a.aluiq (Asm::SUB, RSP, 8);
	a.movq (XS, RDI);
	a.movq (XPT, Mb (XS, OFF (pages)));
	a.movq (XTK, RDX);
	a.stmxcsr (Mb (RSP, 0));
	// MXCSR de l'invite : exceptions masquees, RC = RMode (bits 22 et 23 echanges), FZ : FTZ et DAZ
	a.mov (RAX, Mb (XS, OFF (fpscr)));
	a.movr (RCX, RAX); a.shi (Asm::SHR, RCX, 22); a.alui (Asm::AND, R_ (RCX), 1); a.shi (Asm::SHL, RCX, 14);
	a.movr (RDX, RAX); a.shi (Asm::SHR, RDX, 23); a.alui (Asm::AND, R_ (RDX), 1); a.shi (Asm::SHL, RDX, 13);
	a.alu (Asm::OR, RCX, R_ (RDX));
	a.alui (Asm::OR, R_ (RCX), 0x1F80);
	a.bti (R_ (RAX), 24);
	u8 *nofz = a.jcc (CAE);
	a.alui (Asm::OR, R_ (RCX), 0x8040);
	Asm::patch (nofz, a.p);
	a.mov (Mb (RSP, 4), RCX);
	a.ldmxcsr (Mb (RSP, 4));
	a.mov (RDX, Mb (XS, OFF (cpsr)));
	g.a = a; g.flagsFromArm (RDX); a = g.a;
	a.jmpr (RSI);
	// la sortie : esi = pc | Thumb
	j->exitKey = a.p;
	a.mov (Mb (XS, OFF (key)), KEY);
	a.movr (RAX, FL); a.alui (Asm::AND, R_ (RAX), 0xC000); a.shi (Asm::SHL, RAX, 16);
	a.movr (RCX, FL); a.alui (Asm::AND, R_ (RCX), 0x100); a.shi (Asm::SHL, RCX, 21); a.alu (Asm::OR, RAX, R_ (RCX));
	a.movr (RCX, FL); a.alui (Asm::AND, R_ (RCX), 1); a.shi (Asm::SHL, RCX, 28); a.alu (Asm::OR, RAX, R_ (RCX));
	a.mov (RCX, Mb (XS, OFF (cpsr))); a.alui (Asm::AND, R_ (RCX), 0x0FFFFFFF); a.alu (Asm::OR, RCX, R_ (RAX));
	a.mov (Mb (XS, OFF (cpsr)), RCX);
	// les drapeaux de MXCSR : IE -> IOC, ZE OE UE PE -> DZC OFC UFC IXC
	a.stmxcsr (Mb (RSP, 4));
	a.mov (RAX, Mb (RSP, 4));
	a.movr (RCX, RAX); a.alui (Asm::AND, R_ (RCX), 1);
	a.shi (Asm::SHR, RAX, 1); a.alui (Asm::AND, R_ (RAX), 0x1E); a.alu (Asm::OR, RAX, R_ (RCX));
	a.alu (Asm::OR, Mb (XS, OFF (fpscr)), RAX);
	a.movq (Mb (XS, OFF (ticksOut)), XTK);
	a.ldmxcsr (Mb (RSP, 0));
	a.aluiq (Asm::ADD, RSP, 8);
	a.pop (R15); a.pop (R14); a.pop (R13); a.pop (R12); a.pop (RBP); a.pop (RBX);
	a.ret ();
	// le chainage : esi = pc | Thumb ; les drapeaux de l'invite sont dans r15d, ceux de l'hote ne comptent pas
	j->lookup = a.p;
	a.movq (RAX, Mb (XS, OFF (fast)));
	a.movr (RCX, KEY); a.shi (Asm::SHR, RCX, 1); a.alui (Asm::AND, R_ (RCX), (1 << FAST_BITS) - 1); a.shi (Asm::SHL, RCX, 4);
	a.aluq (Asm::ADD, RAX, R_ (RCX));
	a.alu (Asm::CMP, KEY, Mb (RAX, 0));
	a.jccTo (CNE, j->exitKey);
	a.jmpm (Mb (RAX, 8));
	j->enter = (void (*) (Arm11 *, u8 *, s64)) (void *) enter;
	j->base = (u32) (a.p - j->buf);
	flushAll (j);
}

void Arm11::jitRun ()
{
	Jit *j = jit;
	Machine *M = m;
	while (M->ticksLeft > 0 && !halted)
	{
		if (noJit || forceStep || (fpscr & 0x00370000) || (cpsr & 0x200))
		{
			forceStep = 0;
			step ();
			continue;
		}
		const u32 k = r[15] | (cpsr >> 5 & 1);
		Block *b = find (j, k);
		if (!b) b = compile (*this, k);
		if (b->interp || (s64) b->n > M->ticksLeft) { step (); continue; }
		const s64 t0 = M->ticksLeft;
		blocksRun++;
		if (traceTo && M->now >= traceFrom && M->now < traceTo)		// (le format de l'interprete)
		{
			printf ("%llu %08x %08x", (unsigned long long) M->now, (unsigned) r[15], (unsigned) (cpsr & 0xF00F0020));
			for (int i = 0; i < 15; i++) printf (" %08x", (unsigned) r[i]);
			printf (" %08x", (unsigned) (fpscr & 0xF0000000));
			if (traceVfp) { u32 h = 0; for (int i = 0; i < 32; i++) h = (h ^ vfp[i]) * 16777619u; printf (" %08x", (unsigned) h); }
			printf ("%c", 10);
		}
		j->enter (this, b->code, t0);
		M->now += (u64) (t0 - ticksOut);
		M->ticksLeft = ticksOut;
		r[15] = key & ~1u;
		cpsr = (cpsr & ~0x20u) | (key & 1) << 5;
	}
}

void Arm11::invalidate (u32 va, u32 size)
{
	Jit *j = jit;
	if (!j || !size) return;
	for (u32 p = va >> PAGE_BITS; p <= (va + size - 1) >> PAGE_BITS; p++)
		if (j->codePage[p >> 3] >> (p & 7) & 1) { flushAll (j); return; }
}

Arm11::~Arm11 ()
{
	if (!jit) return;
	munmap (jit->buf, CODE_SIZE);
	free (jit->blocks); free (jit->fast); free (jit->pend); free (jit->codePage); free (jit);
}

void arm11Say (Cpu *cpu, FILE *o)
{
	Arm11 *c = (Arm11 *) cpu;
	if (!c->jit) return;
	fprintf (o, "arm11 : %llu blocs lances, %llu instructions a l'interprete, %llu blocs traduits, %llu vidages, %u octets de code\n", (unsigned long long) c->blocksRun, (unsigned long long) c->steps, (unsigned long long) c->jit->compiled, (unsigned long long) c->jit->flushes, c->jit->pos);
	for (int i = 0; i < 256; i++) if (c->jit->interpOps[i][1] > 8) fprintf (o, "  %08x x %u\n", c->jit->interpOps[i][0], c->jit->interpOps[i][1]);
}

}

#endif
