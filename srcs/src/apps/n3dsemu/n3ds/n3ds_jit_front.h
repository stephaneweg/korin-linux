//
// n3ds/n3ds_jit_front.h -- ce que les deux recompilateurs de l'ARM11 partagent (n3ds_jit.cpp vers A64, n3ds_jit_x64.cpp
// vers x86-64) : un bloc decode, Thumb recrit en ARM, la nature de chaque instruction, les drapeaux qu'elle lit, definit
// et dont la suite a besoin. A inclure par un seul source : celui de l'hote (thumbToArm sert aussi a l'interprete).
//
#ifndef ONYX_N3DS_JIT_FRONT_H
#define ONYX_N3DS_JIT_FRONT_H

#include "n3ds/n3ds_arm.h"

namespace n3ds {

enum { MAX_INS = 64 };
enum { F_N = 8, F_Z = 4, F_C = 2, F_V = 1, FALL = 15 };

// ---- un bloc, decode ---------------------------------------------------------------------------------------------------
enum Kind { K_DP, K_MUL, K_MULL, K_LDST, K_LDSTH, K_LDRD, K_BLOCK, K_B, K_BX, K_CLZ, K_THUMB_BL, K_TBRANCH, K_NOP, K_EXT, K_REV, K_TLS, K_LDREX, K_STREX,
	K_VDATA, K_VMOV, K_VMOV2, K_VMRS, K_VLS, K_VLM, K_INTERP };

struct Ins
{
	u32 addr, op, raw, pcv;
	int kind, cond;
	u8 flagsUse, flagsDef, flagsNeed, liveAfter;
	bool ends;
	u32 target;
	bool link, toArm, toThumb;
};

static const u8 COND_USE[16] = { F_Z, F_Z, F_C, F_C, F_N, F_N, F_V, F_V, F_C | F_Z, F_C | F_Z, F_N | F_V, F_N | F_V, F_N | F_Z | F_V, F_N | F_Z | F_V, 0, 0 };
static inline u32 ror32 (u32 v, int n) { n &= 31; return n ? (v >> n) | (v << (32 - n)) : v; }

// une instruction Thumb en ARM : 0 = pas d'equivalent
u32 thumbToArm (u32 t)
{
	u32 rd = t & 7, rs = (t >> 3) & 7;
	switch (t >> 13)
	{
	case 0:
		if ((t >> 11) == 3)
		{
			u32 rn = (t >> 6) & 7;
			if (t & 0x400) return ((t & 0x200) ? 0xE2500000u : 0xE2900000u) | (rs << 16) | (rd << 12) | rn;
			return ((t & 0x200) ? 0xE0500000u : 0xE0900000u) | (rs << 16) | (rd << 12) | rn;
		}
		return 0xE1B00000u | (rd << 12) | (((t >> 6) & 31) << 7) | (((t >> 11) & 3) << 5) | rs;
	case 1:
	{
		u32 r = (t >> 8) & 7, imm = t & 0xFF;
		switch ((t >> 11) & 3)
		{
		case 0: return 0xE3B00000u | (r << 12) | imm;
		case 1: return 0xE3500000u | (r << 16) | imm;
		case 2: return 0xE2900000u | (r << 16) | (r << 12) | imm;
		default: return 0xE2500000u | (r << 16) | (r << 12) | imm;
		}
	}
	case 2:
		if ((t >> 10) == 0x10)
		{
			switch ((t >> 6) & 15)
			{
			case 0: return 0xE0100000u | (rd << 16) | (rd << 12) | rs;
			case 1: return 0xE0300000u | (rd << 16) | (rd << 12) | rs;
			case 2: return 0xE1B00010u | (rd << 12) | (rs << 8) | (0 << 5) | rd;
			case 3: return 0xE1B00010u | (rd << 12) | (rs << 8) | (1 << 5) | rd;
			case 4: return 0xE1B00010u | (rd << 12) | (rs << 8) | (2 << 5) | rd;
			case 5: return 0xE0B00000u | (rd << 16) | (rd << 12) | rs;
			case 6: return 0xE0D00000u | (rd << 16) | (rd << 12) | rs;
			case 7: return 0xE1B00010u | (rd << 12) | (rs << 8) | (3 << 5) | rd;
			case 8: return 0xE1100000u | (rd << 16) | rs;
			case 9: return 0xE2700000u | (rs << 16) | (rd << 12);
			case 10: return 0xE1500000u | (rd << 16) | rs;
			case 11: return 0xE1700000u | (rd << 16) | rs;
			case 12: return 0xE1900000u | (rd << 16) | (rd << 12) | rs;
			case 13: return 0xE0100090u | (rd << 16) | (rd << 8) | rs;
			case 14: return 0xE1D00000u | (rd << 16) | (rd << 12) | rs;
			default: return 0xE1F00000u | (rd << 12) | rs;
			}
		}
		if ((t >> 10) == 0x11)
		{
			u32 hd = (t & 7) | ((t >> 4) & 8), hs = (t >> 3) & 15;
			switch ((t >> 8) & 3)
			{
			case 0: return 0xE0800000u | (hd << 16) | (hd << 12) | hs;
			case 1: return 0xE1500000u | (hd << 16) | hs;
			case 2: return 0xE1A00000u | (hd << 12) | hs;
			default: return ((t & 0x80) ? 0xE12FFF30u : 0xE12FFF10u) | hs;
			}
		}
		if ((t >> 11) == 9) return 0xE59F0000u | (((t >> 8) & 7) << 12) | ((t & 0xFF) * 4);
		{
			u32 ro = (t >> 6) & 7, base = (rs << 16) | (rd << 12) | ro;
			switch ((t >> 9) & 7)
			{
			case 0: return 0xE7800000u | base;
			case 1: return 0xE18000B0u | base;
			case 2: return 0xE7C00000u | base;
			case 3: return 0xE19000D0u | base;
			case 4: return 0xE7900000u | base;
			case 5: return 0xE19000B0u | base;
			case 6: return 0xE7D00000u | base;
			default: return 0xE19000F0u | base;
			}
		}
	case 3:
	{
		u32 imm = (t >> 6) & 31;
		bool byte = t & 0x1000, load = t & 0x800;
		u32 base = (rs << 16) | (rd << 12);
		if (byte) return (load ? 0xE5D00000u : 0xE5C00000u) | base | imm;
		return (load ? 0xE5900000u : 0xE5800000u) | base | (imm * 4);
	}
	case 4:
		if (!(t & 0x1000))
		{
			u32 off = ((t >> 6) & 31) * 2;
			return ((t & 0x800) ? 0xE1D000B0u : 0xE1C000B0u) | (rs << 16) | (rd << 12) | ((off & 0xF0) << 4) | (off & 0xF);
		}
		return ((t & 0x800) ? 0xE59D0000u : 0xE58D0000u) | (((t >> 8) & 7) << 12) | ((t & 0xFF) * 4);
	case 5:
		if (!(t & 0x1000)) return ((t & 0x800) ? 0xE28D0F00u : 0xE28F0F00u) | (((t >> 8) & 7) << 12) | (t & 0xFF);
		if ((t & 0x0F00) == 0x0000) return ((t & 0x80) ? 0xE24DDF00u : 0xE28DDF00u) | (t & 0x7F);
		if ((t & 0x0F00) == 0x0200)						// SXTH, SXTB, UXTH, UXTB
		{
			static const u32 X[4] = { 0xE6BF0070u, 0xE6AF0070u, 0xE6FF0070u, 0xE6EF0070u };
			return X[(t >> 6) & 3] | (rd << 12) | rs;
		}
		if ((t & 0x0F00) == 0x0A00)						// REV, REV16, REVSH
		{
			static const u32 X[4] = { 0xE6BF0F30u, 0xE6BF0FB0u, 0, 0xE6FF0FB0u };
			return X[(t >> 6) & 3] ? X[(t >> 6) & 3] | (rd << 12) | rs : 0;
		}
		if ((t & 0x0600) == 0x0400)
		{
			u32 list = t & 0xFF;
			if (t & 0x800) return 0xE8BD0000u | list | ((t & 0x100) ? 0x8000u : 0);
			return 0xE92D0000u | list | ((t & 0x100) ? 0x4000u : 0);
		}
		return 0;
	case 6:
		if (!(t & 0x1000))
		{
			if (!(t & 0xFF)) return 0;
			u32 rb = (t >> 8) & 7, list = t & 0xFF;
			// (LDMIA avec la base dans la liste : pas d'ecriture de la base)
			if ((t & 0x800) && (list >> rb & 1)) return 0xE8900000u | (rb << 16) | list;
			return ((t & 0x800) ? 0xE8B00000u : 0xE8A00000u) | (rb << 16) | list;
		}
		return 0;
	default: return 0;
	}
}

static void interp (Ins &in) { in.kind = K_INTERP; in.ends = true; in.flagsUse = FALL; }

// la nature de l'instruction ARM, ses drapeaux, si elle finit le bloc
static void classify (Ins &in)
{
	const u32 op = in.op;
	in.cond = (int) (op >> 28);
	in.flagsUse = in.cond < 14 ? COND_USE[in.cond] : 0;
	in.flagsDef = 0; in.ends = false; in.link = in.toArm = in.toThumb = false;
	if (in.cond == 15)
	{
		if ((op & 0xFD70F000) == 0xF550F000) { in.kind = K_NOP; in.cond = 14; return; }		// PLD
		if ((op & 0xFE000000) == 0xFA000000)							// BLX immediat
		{
			in.kind = K_B; in.cond = 14; in.ends = true; in.link = true; in.toThumb = true; in.flagsUse = 0;
			in.target = in.pcv + (u32) ((s32) (op << 8) >> 6) + (op >> 23 & 2);
			return;
		}
		interp (in);
		return;
	}
	switch ((op >> 25) & 7)
	{
	case 0: case 1:
		if ((op & 0x0E000090) == 0x00000090)
		{
			if ((op & 0x60) == 0)
			{
				if ((op & 0x0FC000F0) == 0x00000090) { in.kind = K_MUL; if (op & 0x00100000) in.flagsDef = F_N | F_Z; return; }
				if ((op & 0x0F8000F0) == 0x00800090) { in.kind = K_MULL; if (op & 0x00100000) in.flagsDef = F_N | F_Z; return; }
				if ((op & 0x0FF00FF0) == 0x01800F90) { in.kind = K_STREX; return; }
				if ((op & 0x0FF00FFF) == 0x01900F9F) { in.kind = K_LDREX; return; }
				interp (in);
				return;
			}
			const u32 sh = (op >> 5) & 3;
			const bool L = op & 0x00100000;
			if (!L && sh >= 2)							// LDRD, STRD
			{
				if ((op >> 12 & 1) || (op >> 12 & 15) == 14) { interp (in); return; }
				in.kind = K_LDRD;
				return;
			}
			in.kind = K_LDSTH;
			if (L && ((op >> 12) & 15) == 15) { in.ends = true; in.flagsUse = FALL; }
			return;
		}
		if ((op & 0x01900000) == 0x01000000 && !(op & 0x02000000))			// l'espace des divers
		{
			if ((op & 0x0FFFFFD0) == 0x012FFF10) { in.kind = K_BX; in.ends = true; in.flagsUse |= 0; in.link = op & 0x20; return; }
			if ((op & 0x0FFF0FF0) == 0x016F0F10) { in.kind = K_CLZ; return; }
			interp (in);
			return;
		}
		if ((op & 0x0FFFFF00) == 0x0320F000) { in.kind = K_NOP; return; }		// NOP, YIELD, WFE, WFI, SEV
		if ((op & 0x0FB00000) == 0x03200000 || (op & 0x0FB00000) == 0x03000000) { interp (in); return; }
		{
			in.kind = K_DP;
			const int opc = (int) (op >> 21) & 15, rd = (int) (op >> 12) & 15;
			const bool S = op & 0x00100000, regShift = !(op & 0x02000000) && (op & 0x10);
			const bool rrx = !(op & 0x02000000) && !(op & 0x10) && ((op >> 5) & 3) == 3 && !((op >> 7) & 31);
			if (rrx) in.flagsUse |= F_C;
			if (opc == 5 || opc == 6 || opc == 7) in.flagsUse |= F_C;
			if (rd == 15 && (opc < 8 || opc > 11))
			{
				if (S) { interp (in); return; }
				in.ends = true;
			}
			if (S)
			{
				const bool logical = opc < 2 || opc == 8 || opc == 9 || opc >= 12;
				if (!logical) in.flagsDef = FALL;
				else
				{
					in.flagsDef = F_N | F_Z;
					if (op & 0x02000000) { if ((op >> 8) & 15) in.flagsDef |= F_C; }
					else if (regShift) { in.flagsUse |= F_C; in.flagsDef |= F_C; }
					else if (((op >> 7) & 31) || ((op >> 5) & 3)) in.flagsDef |= F_C;
				}
			}
			return;
		}
	case 2: case 3:
		if ((op & 0x02000010) == 0x02000010)
		{
			const u32 f = op >> 20 & 0x1F, sub = op >> 5 & 7;
			if (sub == 3 && (f & 0x18) == 0x08 && (f & 3) != 0) { in.kind = K_EXT; return; }	// SXTB, UXTH, ... (sans les 16 x 2)
			if (f == 0x0B && (sub == 1 || sub == 5)) { in.kind = K_REV; return; }
			if (f == 0x0F && sub == 5) { in.kind = K_REV; return; }
			interp (in);
			return;
		}
		in.kind = K_LDST;
		if (((op >> 12) & 15) == 15 && (op & 0x00100000)) { in.ends = true; in.flagsUse = FALL; }
		if ((op & 0x02000000) && ((op >> 5) & 3) == 3 && !((op >> 7) & 31)) in.flagsUse |= F_C;
		if (!(op & 0x01000000) && (op & 0x00200000)) { interp (in); return; }			// (LDRT, STRT)
		return;
	case 4:
		if ((op & 0x00400000) || !(op & 0xFFFF)) { interp (in); return; }
		if ((op & 0x000F0000) == 0x000F0000) { interp (in); return; }
		in.kind = K_BLOCK;
		if ((op & 0x00108000) == 0x00108000) { in.ends = true; in.flagsUse = FALL; }
		return;
	case 5:
		in.kind = K_B;
		in.target = in.pcv + (u32) ((s32) (op << 8) >> 6);
		in.link = op & 0x01000000;
		if (in.cond == 14) in.ends = true;
		return;
	case 6:
		if ((op & 0x0E00) == 0x0A00)
		{
			if ((op & 0x0FE00000) == 0x0C400000)
			{
				if ((op >> 12 & 15) == 15 || (op >> 16 & 15) == 15) { interp (in); return; }
				in.kind = K_VMOV2;
				return;
			}
			if ((op & 0x01200000) == 0x01000000) { in.kind = K_VLS; return; }		// VLDR, VSTR
			const u32 imm = op & 0xFF, rn = op >> 16 & 15;
			if (rn == 15 || !imm || imm & 1 && (op & 0x100) || imm > 32) { interp (in); return; }
			if ((op & 0x01200000) == 0x01200000 || (op & 0x01800000) == 0x00800000 ) { in.kind = K_VLM; return; }
			interp (in);
			return;
		}
		interp (in);
		return;
	default:
		if ((op & 0x0F000E10) == 0x0E000A00)
		{
			// (la double precision n'a ici que d0-d15)
			const u32 opc1 = op >> 20 & 0xB, opc2 = op >> 16 & 15, N = op >> 7 & 1, dbl = op >> 8 & 1;
			if (opc1 != 0xB)
			{
				const u32 k = opc1 << 1 | (op >> 6 & 1);
				if ((k > 7 && k != 0x10) || (dbl && ((op >> 22 & 1) || N || (op >> 5 & 1)))) { interp (in); return; }
				in.kind = K_VDATA;
				return;
			}
			if (!(op >> 6 & 1)) { interp (in); return; }
			if (opc2 > 13 || opc2 == 2 || opc2 == 3 || opc2 == 6 || (opc2 >= 9 && opc2 <= 11)) { interp (in); return; }
			if (opc2 == 7 && !N) { interp (in); return; }
			in.kind = K_VDATA;
			return;
		}
		if ((op & 0x0FE00F10) == 0x0E000A10 && (op >> 12 & 15) != 15) { in.kind = K_VMOV; return; }	// VMOV Sn <-> Rt
		if ((op & 0x0FFFFFFF) == 0x0EF1FA10) { in.kind = K_VMRS; in.flagsDef = FALL; return; }	// VMRS APSR_nzcv, FPSCR
		if ((op & 0x0FFF0FFF) == 0x0E1D0F70 && (op >> 12 & 15) != 15) { in.kind = K_TLS; return; }	// MRC p15, 0, Rt, c13, c0, 3
		if ((op & 0x0FFF0F10) == 0x0E070F10) { in.kind = K_NOP; return; }			// MCR p15, 0, Rt, c7, ... : barrieres, cache
		interp (in);
		return;
	}
}

static int decode (Arm11 &c, u32 pc, bool thumb, Ins *ins)
{
	Memory &mem = c.m->mem;
	int n = 0;
	u32 a = pc;
	while (n < MAX_INS)
	{
		Ins &in = ins[n];
		const u8 *p = mem.ptr (a);
		if (!p) break;
		in.addr = a; in.target = 0; in.link = in.toArm = in.toThumb = false;
		if (thumb)
		{
			const u32 t = *(const u16 *) p;
			in.raw = t; in.pcv = a + 4; in.ends = false; in.flagsDef = 0; in.cond = 14;
			if ((t >> 11) == 0x1E)
			{
				const u8 *q = mem.ptr (a + 2);
				const u32 t2 = q ? *(const u16 *) q : 0;
				if ((t2 >> 11) == 0x1F || (t2 >> 11) == 0x1D)
				{
					const u32 lr = a + 4 + (u32) ((s32) (t << 21) >> 9);
					in.op = 0; in.kind = K_THUMB_BL; in.flagsUse = 0; in.ends = true; in.link = true;
					in.addr = a; in.pcv = a + 4;
					if ((t2 >> 11) == 0x1F) in.target = (lr + ((t2 & 0x7FF) << 1)) & ~1u;
					else { in.target = (lr + ((t2 & 0x7FF) << 1)) & ~3u; in.toArm = true; }
					n++;
					break;
				}
				in.op = 0; interp (in); n++; break;
			}
			if ((t >> 12) == 0xD && ((t >> 8) & 15) < 14)
			{
				in.op = 0; in.kind = K_TBRANCH; in.cond = (int) (t >> 8) & 15; in.flagsUse = COND_USE[in.cond];
				in.target = a + 4 + (u32) ((s32) (s8) (t & 0xFF) * 2);
				n++; a += 2;
				continue;
			}
			if ((t >> 11) == 0x1C)
			{
				in.op = 0; in.kind = K_TBRANCH; in.flagsUse = 0; in.ends = true;
				in.target = a + 4 + (u32) ((s32) (t << 21) >> 20);
				n++;
				break;
			}
			const u32 arm = thumbToArm (t);
			if (!arm) { in.op = 0; interp (in); n++; break; }
			in.op = arm;
			if ((t >> 11) == 9 || ((t >> 12) == 0xA && !(t & 0x800))) in.pcv = (a + 4) & ~3u;
			classify (in);
			n++; a += 2;
			if (in.ends) break;
		}
		else
		{
			const u32 op = *(const u32 *) p;
			in.raw = op; in.op = op; in.pcv = a + 8;
			classify (in);
			n++; a += 4;
			if (in.ends) break;
		}
	}
	// le dernier traduit s'arrete devant ce qui est a l'interprete (sauf si c'est le seul)
	for (int k = 0; k < n; k++) if (ins[k].kind == K_INTERP) { n = k ? k : 1; break; }
	u8 live = FALL;
	for (int k = n - 1; k >= 0; k--)
	{
		Ins &in = ins[k];
		in.flagsNeed = in.flagsDef & live;
		in.liveAfter = live;
		// (un saut conditionnel qui sort du bloc : apres lui, ailleurs, tous les drapeaux peuvent servir)
		if (in.cond < 14 && (in.kind == K_B || in.kind == K_TBRANCH)) live = FALL;
		else if (in.cond < 14) live = (u8) (in.flagsUse | live);
		else live = (u8) (in.flagsUse | (live & ~in.flagsDef));
	}
	return n;
}

}

#endif
