// Runs the web game's own script inside Unreal.
//
// The script is the very same one the web page uses (Content/HeistData/index.html).
// A small "pretend browser" (prelude.js) writes down everything the script wants drawn:
//   * 3D triangles  -> handed to Unreal, which draws them with its own lights and shadows
//   * the flat HUD  -> painted here into a picture, which Unreal shows on top
//   * sounds        -> handed to Unreal's audio
// The Mac's built-in JavaScript engine (JavaScriptCore) runs the script.

#include "HeistVM.h"
#include "NightHeist.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

#include "Mac/MacSystemIncludes.h"      // lets Mac system headers and Unreal's own names live side by side

THIRD_PARTY_INCLUDES_START
#include <JavaScriptCore/JavaScriptCore.h>
#include <CoreGraphics/CoreGraphics.h>
#include <CoreText/CoreText.h>
THIRD_PARTY_INCLUDES_END

namespace
{
	const int32 HUD_W = 1920, HUD_H = 1280;      // the web game's 960 x 640 screen, drawn at double size so it stays sharp

	JSStringRef MakeJS(const FString& S) { return JSStringCreateWithCharacters(reinterpret_cast<const JSChar*>(*S), S.Len()); }
	FString FromJS(JSStringRef S)
	{
		return S ? FString::ConstructFromPtrSize(reinterpret_cast<const TCHAR*>(JSStringGetCharactersPtr(S)), (int32)JSStringGetLength(S)) : FString();
	}
	FString ValueToString(JSContextRef Ctx, JSValueRef V)
	{
		if (!V) return FString();
		JSStringRef S = JSValueToStringCopy(Ctx, V, nullptr);
		FString Out = FromJS(S);
		if (S) JSStringRelease(S);
		return Out;
	}
	JSValueRef GetProp(JSContextRef Ctx, JSObjectRef O, const char* Name)
	{
		if (!O) return nullptr;
		JSStringRef S = JSStringCreateWithUTF8CString(Name);
		JSValueRef V = JSObjectGetProperty(Ctx, O, S, nullptr);
		JSStringRelease(S);
		return V;
	}
	JSObjectRef GetObj(JSContextRef Ctx, JSObjectRef O, const char* Name)
	{
		JSValueRef V = GetProp(Ctx, O, Name);
		return V && JSValueIsObject(Ctx, V) ? JSValueToObject(Ctx, V, nullptr) : nullptr;
	}
	double GetNum(JSContextRef Ctx, JSObjectRef O, const char* Name)
	{
		JSValueRef V = GetProp(Ctx, O, Name);
		return V ? JSValueToNumber(Ctx, V, nullptr) : 0.0;
	}
	template <class T>
	const T* TypedData(JSContextRef Ctx, JSValueRef V, int32* OutLen)
	{
		if (OutLen) *OutLen = 0;
		if (!V || !JSValueIsObject(Ctx, V)) return nullptr;
		if (JSValueGetTypedArrayType(Ctx, V, nullptr) == kJSTypedArrayTypeNone) return nullptr;
		JSObjectRef O = JSValueToObject(Ctx, V, nullptr);
		void* P = JSObjectGetTypedArrayBytesPtr(Ctx, O, nullptr);
		if (!P) return nullptr;
		const size_t Off = JSObjectGetTypedArrayByteOffset(Ctx, O, nullptr);
		if (OutLen) *OutLen = (int32)JSObjectGetTypedArrayLength(Ctx, O, nullptr);
		return reinterpret_cast<const T*>(static_cast<uint8*>(P) + Off);
	}

	// ------------------------------------------------------------------ the 2D canvas
	struct FCanvasState
	{
		CGFloat Fill[4] = { 0, 0, 0, 1 };
		CGFloat Stroke[4] = { 0, 0, 0, 1 };
		bool bGrad = false;
		double Grad[27] = { 0 };
		double LineWidth = 1, Alpha = 1, FontSize = 10;
		int32 Cap = 0, Join = 0, Comp = 0, Bold = 0, Fam = 0, Align = 0, Base = 0;
	};

	struct FCanvasTarget
	{
		CGContextRef Ctx = nullptr;
		int32 W = 0, H = 0;
		CGAffineTransform Base, BaseInv;
		CGMutablePathRef Path = nullptr;
		FCanvasState S;
		TArray<FCanvasState> Stack;
		TArray<uint8> Pixels;

		void Init(int32 InW, int32 InH, CGColorSpaceRef Space, bool bOwnPixels)
		{
			W = FMath::Max(1, InW); H = FMath::Max(1, InH);
			void* Data = nullptr;
			if (bOwnPixels) { Pixels.SetNumZeroed(W * H * 4); Data = Pixels.GetData(); }
			Ctx = CGBitmapContextCreate(Data, W, H, 8, W * 4, Space, (CGBitmapInfo)kCGImageAlphaPremultipliedFirst | (CGBitmapInfo)kCGBitmapByteOrder32Little);
			CGContextTranslateCTM(Ctx, 0, H);
			CGContextScaleCTM(Ctx, 1, -1);          // the web counts y downwards
			Base = CGContextGetCTM(Ctx);
			BaseInv = CGAffineTransformInvert(Base);
			Path = CGPathCreateMutable();
		}
		void Free()
		{
			if (Path) CGPathRelease(Path);
			if (Ctx) CGContextRelease(Ctx);
			Path = nullptr; Ctx = nullptr;
		}
		// the transform the script has set, on top of the plain canvas
		CGAffineTransform Rel() const { return CGAffineTransformConcat(CGContextGetCTM(Ctx), BaseInv); }
	};

	TMap<uint32, CTFontRef> GFonts;
	CGColorSpaceRef GSpace = nullptr;

	CTFontRef GetFont(int32 Bold, int32 Fam, double Size)
	{
		const uint32 Key = (uint32)(Fam & 1) | ((uint32)(Bold & 1) << 1) | ((uint32)FMath::RoundToInt(Size * 4.0) << 2);
		if (CTFontRef* Found = GFonts.Find(Key)) return *Found;
		CFStringRef Name = Fam == 1 ? CFSTR("Impact") : Bold ? CFSTR("TrebuchetMS-Bold") : CFSTR("TrebuchetMS");
		CTFontRef Font = CTFontCreateWithName(Name, Size, nullptr);
		GFonts.Add(Key, Font);
		return Font;
	}
	CTLineRef MakeLine(const FString& Str, CTFontRef Font)
	{
		CFStringRef S = CFStringCreateWithCharacters(kCFAllocatorDefault, reinterpret_cast<const UniChar*>(*Str), Str.Len());
		const void* Keys[] = { kCTFontAttributeName };
		const void* Vals[] = { Font };
		CFDictionaryRef Attr = CFDictionaryCreate(kCFAllocatorDefault, Keys, Vals, 1, &kCFTypeDictionaryKeyCallBacks, &kCFTypeDictionaryValueCallBacks);
		CFAttributedStringRef AS = CFAttributedStringCreate(kCFAllocatorDefault, S, Attr);
		CTLineRef Line = CTLineCreateWithAttributedString(AS);
		CFRelease(AS); CFRelease(Attr); CFRelease(S);
		return Line;
	}

	// fill or outline a path that is already in plain canvas pixels
	void Paint(FCanvasTarget& T, CGPathRef P, bool bStroke)
	{
		const FCanvasState& S = T.S;
		const CGAffineTransform M = T.Rel();
		CGContextSaveGState(T.Ctx);
		CGContextConcatCTM(T.Ctx, CGAffineTransformInvert(M));
		CGContextSetAlpha(T.Ctx, FMath::Clamp(S.Alpha, 0.0, 1.0));
		CGContextSetBlendMode(T.Ctx, S.Comp == 1 ? kCGBlendModeDestinationOut : kCGBlendModeNormal);
		CGContextAddPath(T.Ctx, P);
		if (bStroke)
		{
			CGContextSetRGBStrokeColor(T.Ctx, S.Stroke[0], S.Stroke[1], S.Stroke[2], S.Stroke[3]);
			CGContextSetLineWidth(T.Ctx, S.LineWidth * FMath::Sqrt(FMath::Abs(M.a * M.d - M.b * M.c)));
			CGContextSetLineCap(T.Ctx, S.Cap == 1 ? kCGLineCapRound : S.Cap == 2 ? kCGLineCapSquare : kCGLineCapButt);
			CGContextSetLineJoin(T.Ctx, S.Join == 1 ? kCGLineJoinRound : S.Join == 2 ? kCGLineJoinBevel : kCGLineJoinMiter);
			CGContextStrokePath(T.Ctx);
		}
		else if (S.bGrad)
		{
			const double* G = S.Grad;
			const int32 N = FMath::Clamp((int32)G[6], 0, 4);
			CGFloat Comps[16], Locs[4];
			for (int32 k = 0; k < N; k++)
			{
				Locs[k] = G[7 + k * 5];
				for (int32 j = 0; j < 4; j++) Comps[k * 4 + j] = G[8 + k * 5 + j];
			}
			CGContextClip(T.Ctx);
			CGContextConcatCTM(T.Ctx, M);
			if (N >= 2)
			{
				CGGradientRef Grad = CGGradientCreateWithColorComponents(GSpace, Comps, Locs, N);
				const CGGradientDrawingOptions Opt = kCGGradientDrawsBeforeStartLocation | kCGGradientDrawsAfterEndLocation;
				auto Draw = [&](CGContextRef C)
				{
					if (G[2] >= 0) CGContextDrawRadialGradient(C, Grad, CGPointMake(G[0], G[1]), G[2], CGPointMake(G[3], G[4]), G[5], Opt);
					else CGContextDrawLinearGradient(C, Grad, CGPointMake(G[0], G[1]), CGPointMake(G[3], G[4]), Opt);
				};
				// A gradient over the whole screen (the red "ouch" flash) is slow to paint at full size and has no sharp edges,
				// so paint it at a quarter of the size and stretch it.
				const CGRect Box = CGContextGetClipBoundingBox(T.Ctx);
				const CGRect Dev = CGContextConvertRectToDeviceSpace(T.Ctx, Box);
				bool bDone = false;
				if (Dev.size.width * Dev.size.height > 400000.0 && Box.size.width > 0 && Box.size.height > 0)
				{
					const int32 SW = FMath::Max(8, FMath::CeilToInt32(Dev.size.width / 4.0)), SH = FMath::Max(8, FMath::CeilToInt32(Dev.size.height / 4.0));
					CGContextRef Small = CGBitmapContextCreate(nullptr, SW, SH, 8, SW * 4, GSpace, (uint32)kCGImageAlphaPremultipliedFirst | (uint32)kCGBitmapByteOrder32Little);
					if (Small)
					{
						CGContextScaleCTM(Small, SW / Box.size.width, SH / Box.size.height);
						CGContextTranslateCTM(Small, -Box.origin.x, -Box.origin.y);
						Draw(Small);
						CGImageRef Img = CGBitmapContextCreateImage(Small);
						if (Img)
						{
							CGContextSetInterpolationQuality(T.Ctx, kCGInterpolationLow);
							CGContextDrawImage(T.Ctx, Box, Img);
							CGImageRelease(Img);
							bDone = true;
						}
						CGContextRelease(Small);
					}
				}
				if (!bDone) Draw(T.Ctx);
				CGGradientRelease(Grad);
			}
		}
		else
		{
			CGContextSetRGBFillColor(T.Ctx, S.Fill[0], S.Fill[1], S.Fill[2], S.Fill[3]);
			CGContextFillPath(T.Ctx);
		}
		CGContextRestoreGState(T.Ctx);
	}

	void PaintText(FCanvasTarget& T, const FString& Str, double X, double Y, bool bStroke)
	{
		if (Str.IsEmpty()) return;
		CTFontRef Font = GetFont(T.S.Bold, T.S.Fam, T.S.FontSize);
		CTLineRef Line = MakeLine(Str, Font);
		CGFloat Asc = 0, Desc = 0, Lead = 0;
		const double Wd = CTLineGetTypographicBounds(Line, &Asc, &Desc, &Lead);
		const double X0 = X - (T.S.Align == 1 ? Wd / 2 : T.S.Align == 2 ? Wd : 0);
		const double BaseY = Y + (T.S.Base == 1 ? (Asc - Desc) / 2 : T.S.Base == 2 ? Asc : T.S.Base == 3 ? -Desc : 0);
		const CGAffineTransform M = T.Rel();
		CGMutablePathRef P = CGPathCreateMutable();
		CFArrayRef Runs = CTLineGetGlyphRuns(Line);
		TArray<CGGlyph> Glyphs;
		TArray<CGPoint> Pos;
		for (CFIndex r = 0; r < CFArrayGetCount(Runs); r++)
		{
			CTRunRef Run = (CTRunRef)CFArrayGetValueAtIndex(Runs, r);
			CTFontRef RunFont = (CTFontRef)CFDictionaryGetValue(CTRunGetAttributes(Run), kCTFontAttributeName);
			if (!RunFont) RunFont = Font;
			const CFIndex N = CTRunGetGlyphCount(Run);
			Glyphs.SetNumUninitialized(N);
			Pos.SetNumUninitialized(N);
			CTRunGetGlyphs(Run, CFRangeMake(0, 0), Glyphs.GetData());
			CTRunGetPositions(Run, CFRangeMake(0, 0), Pos.GetData());
			for (CFIndex i = 0; i < N; i++)
			{
				CGPathRef G = CTFontCreatePathForGlyph(RunFont, Glyphs[i], nullptr);
				if (!G) continue;
				CGAffineTransform Tm = CGAffineTransformMake(1, 0, 0, -1, X0 + Pos[i].x, BaseY - Pos[i].y);
				Tm = CGAffineTransformConcat(Tm, M);
				CGPathAddPath(P, &Tm, G);
				CGPathRelease(G);
			}
		}
		Paint(T, P, bStroke);
		CGPathRelease(P);
		CFRelease(Line);
	}

	// how many numbers follow each drawing command (must match prelude.js)
	const int8 ARGC[37] = { 0,  0, 0, 2, 1, 2, 6,  0, 2, 2, 0, 6, 5, 8,  4, 6, 4, 0, 0, 0,  4, 4, 4,  4, 4, 1, 1, 1, 1, 1, 3, 1, 1,  3, 3, 6,  27 };

	void Replay(FCanvasTarget& T, const double* B, int32 N, TFunctionRef<FString(int32)> GetStr, TFunctionRef<CGImageRef(int32, int32)> GetImage)
	{
		if (!B || !T.Ctx) return;
		for (int32 i = 0; i < N;)
		{
			const int32 Op = (int32)B[i++];
			if (Op < 1 || Op > 36) break;
			const double* A = B + i;
			i += ARGC[Op];
			if (i > N) break;
			FCanvasState& S = T.S;
			switch (Op)
			{
			case 1: CGContextSaveGState(T.Ctx); T.Stack.Push(S); break;
			case 2: if (T.Stack.Num()) { S = T.Stack.Pop(); CGContextRestoreGState(T.Ctx); } break;
			case 3: CGContextTranslateCTM(T.Ctx, A[0], A[1]); break;
			case 4: CGContextRotateCTM(T.Ctx, A[0]); break;
			case 5: CGContextScaleCTM(T.Ctx, A[0], A[1]); break;
			case 6:
				CGContextConcatCTM(T.Ctx, CGAffineTransformInvert(CGContextGetCTM(T.Ctx)));
				CGContextConcatCTM(T.Ctx, T.Base);
				CGContextConcatCTM(T.Ctx, CGAffineTransformMake(A[0], A[1], A[2], A[3], A[4], A[5]));
				break;
			case 7: CGPathRelease(T.Path); T.Path = CGPathCreateMutable(); break;
			case 8: { const CGAffineTransform M = T.Rel(); CGPathMoveToPoint(T.Path, &M, A[0], A[1]); break; }
			case 9:
			{
				const CGAffineTransform M = T.Rel();
				if (CGPathIsEmpty(T.Path)) CGPathMoveToPoint(T.Path, &M, A[0], A[1]); else CGPathAddLineToPoint(T.Path, &M, A[0], A[1]);
				break;
			}
			case 10: if (!CGPathIsEmpty(T.Path)) CGPathCloseSubpath(T.Path); break;
			case 11: { const CGAffineTransform M = T.Rel(); CGPathAddArc(T.Path, &M, A[0], A[1], A[2], A[3], A[4], A[5] != 0); break; }
			case 12:
			{
				const CGAffineTransform M = T.Rel();
				if (CGPathIsEmpty(T.Path)) CGPathMoveToPoint(T.Path, &M, A[0], A[1]);
				CGPathAddArcToPoint(T.Path, &M, A[0], A[1], A[2], A[3], A[4]);
				break;
			}
			case 13:
			{
				CGAffineTransform M = CGAffineTransformMakeScale(A[2], A[3]);
				M = CGAffineTransformConcat(M, CGAffineTransformMakeRotation(A[4]));
				M = CGAffineTransformConcat(M, CGAffineTransformMakeTranslation(A[0], A[1]));
				M = CGAffineTransformConcat(M, T.Rel());
				CGPathAddArc(T.Path, &M, 0, 0, 1, A[5], A[6], A[7] != 0);
				break;
			}
			case 14: { const CGAffineTransform M = T.Rel(); if (CGPathIsEmpty(T.Path)) CGPathMoveToPoint(T.Path, &M, A[0], A[1]); CGPathAddQuadCurveToPoint(T.Path, &M, A[0], A[1], A[2], A[3]); break; }
			case 15: { const CGAffineTransform M = T.Rel(); if (CGPathIsEmpty(T.Path)) CGPathMoveToPoint(T.Path, &M, A[0], A[1]); CGPathAddCurveToPoint(T.Path, &M, A[0], A[1], A[2], A[3], A[4], A[5]); break; }
			case 16: { const CGAffineTransform M = T.Rel(); CGPathAddRect(T.Path, &M, CGRectMake(A[0], A[1], A[2], A[3])); break; }
			case 17: Paint(T, T.Path, false); break;
			case 18: Paint(T, T.Path, true); break;
			case 19:
			{
				const CGAffineTransform M = T.Rel();
				CGContextConcatCTM(T.Ctx, CGAffineTransformInvert(M));
				CGContextAddPath(T.Ctx, T.Path);
				CGContextClip(T.Ctx);
				CGContextConcatCTM(T.Ctx, M);
				break;
			}
			case 20: case 21:
			{
				const CGAffineTransform M = T.Rel();
				CGMutablePathRef P = CGPathCreateMutable();
				CGPathAddRect(P, &M, CGRectMake(A[0], A[1], A[2], A[3]));
				Paint(T, P, Op == 21);
				CGPathRelease(P);
				break;
			}
			case 22: CGContextClearRect(T.Ctx, CGRectMake(A[0], A[1], A[2], A[3])); break;
			case 23: S.bGrad = false; for (int32 k = 0; k < 4; k++) S.Fill[k] = A[k]; break;
			case 24: for (int32 k = 0; k < 4; k++) S.Stroke[k] = A[k]; break;
			case 25: S.LineWidth = A[0]; break;
			case 26: S.Cap = (int32)A[0]; break;
			case 27: S.Join = (int32)A[0]; break;
			case 28: S.Alpha = A[0]; break;
			case 29: S.Comp = (int32)A[0]; break;
			case 30: S.Bold = (int32)A[0]; S.FontSize = A[1]; S.Fam = (int32)A[2]; break;
			case 31: S.Align = (int32)A[0]; break;
			case 32: S.Base = (int32)A[0]; break;
			case 33: case 34: PaintText(T, GetStr((int32)A[0]), A[1], A[2], Op == 34); break;
			case 35:
			{
				CGImageRef Img = GetImage((int32)A[0], (int32)A[1]);
				if (Img)
				{
					CGContextSaveGState(T.Ctx);
					CGContextSetAlpha(T.Ctx, FMath::Clamp(S.Alpha, 0.0, 1.0));
					CGContextTranslateCTM(T.Ctx, A[2], A[3] + A[5]);
					CGContextScaleCTM(T.Ctx, 1, -1);
					CGContextDrawImage(T.Ctx, CGRectMake(0, 0, A[4], A[5]), Img);
					CGContextRestoreGState(T.Ctx);
				}
				break;
			}
			case 36: S.bGrad = true; for (int32 k = 0; k < 27; k++) S.Grad[k] = A[k]; break;
			default: break;
			}
		}
	}

	// ------------------------------------------------------------------ boxes
	// The game builds everything it draws out of boxes and triangles, a thousand or more every frame on the big levels.
	// Inside Unreal the script runs without its speed-up (macOS only allows that for specially signed apps), which made
	// exactly this part slow. So the two busiest functions are done here in C++; they write the very same numbers.
	inline void PutTri(float* A, const double* P0, const double* P1, const double* P2, const double* C, double M)
	{
		const double ux = P1[0] - P0[0], uy = P1[1] - P0[1], uz = P1[2] - P0[2];
		const double vx = P2[0] - P0[0], vy = P2[1] - P0[1], vz = P2[2] - P0[2];
		double nx = uy * vz - uz * vy, ny = uz * vx - ux * vz, nz = ux * vy - uy * vx;
		double l = sqrt(nx * nx + ny * ny + nz * nz);
		if (!(l > 0.0)) l = 1.0;
		nx /= l; ny /= l; nz /= l;
		const double* P[3] = { P0, P1, P2 };
		for (int32 k = 0; k < 3; k++, A += 10)
		{
			A[0] = (float)P[k][0]; A[1] = (float)P[k][1]; A[2] = (float)P[k][2];
			A[3] = (float)nx; A[4] = (float)ny; A[5] = (float)nz;
			A[6] = (float)C[0]; A[7] = (float)C[1]; A[8] = (float)C[2]; A[9] = (float)M;
		}
	}
	// where in the game's list of numbers the next corner goes (nullptr if there is no room for `Verts` more corners)
	float* BatchSpot(JSContextRef Ctx, JSValueRef Arr, JSValueRef At, int32 Verts)
	{
		if (!JSValueIsObject(Ctx, Arr) || JSValueGetTypedArrayType(Ctx, Arr, nullptr) != kJSTypedArrayTypeFloat32Array) return nullptr;
		JSObjectRef O = (JSObjectRef)Arr;
		const double N = JSValueToNumber(Ctx, At, nullptr);
		const size_t Len = JSObjectGetTypedArrayLength(Ctx, O, nullptr);
		if (!(N >= 0.0) || (N + Verts) * 10.0 > (double)Len) return nullptr;
		void* P = JSObjectGetTypedArrayBytesPtr(Ctx, O, nullptr);
		if (!P) return nullptr;
		return reinterpret_cast<float*>(static_cast<uint8*>(P) + JSObjectGetTypedArrayByteOffset(Ctx, O, nullptr)) + (size_t)N * 10;
	}
	// __native_box(list, at, x0, y0, z0, x1, y1, z1, r, g, b, material [, Tx, Ty, Tz, Tcos, Tsin])
	JSValueRef NativeBox(JSContextRef Ctx, JSObjectRef, JSObjectRef, size_t Argc, const JSValueRef Argv[], JSValueRef*)
	{
		if (Argc < 12) return JSValueMakeUndefined(Ctx);
		float* A = BatchSpot(Ctx, Argv[0], Argv[1], 36);
		if (!A) return JSValueMakeUndefined(Ctx);
		double V[15];
		for (int32 k = 0; k < 15; k++) V[k] = (size_t)(k + 2) < Argc ? JSValueToNumber(Ctx, Argv[k + 2], nullptr) : 0.0;
		const double x0 = V[0], y0 = V[1], z0 = V[2], x1 = V[3], y1 = V[4], z1 = V[5], M = V[9];
		const double* C = V + 6;
		const bool bT = Argc >= 17;
		const double Tx = V[10], Ty = V[11], Tz = V[12], Tc = V[13], Ts = V[14];
		double Pt[8][3];
		auto Set = [&](int32 i, double x, double y, double z)
		{
			if (bT) { Pt[i][0] = Tx + x * Tc - z * Ts; Pt[i][1] = Ty + y; Pt[i][2] = Tz + x * Ts + z * Tc; }
			else { Pt[i][0] = x; Pt[i][1] = y; Pt[i][2] = z; }
		};
		enum { a, b, d, e, f, g, h, i };
		Set(a, x0, y0, z0); Set(b, x1, y0, z0); Set(d, x1, y0, z1); Set(e, x0, y0, z1);
		Set(f, x0, y1, z0); Set(g, x1, y1, z0); Set(h, x1, y1, z1); Set(i, x0, y1, z1);
		static const int32 Quads[6][4] = { { f, g, h, i }, { a, b, d, e }, { a, b, g, f }, { e, d, h, i }, { a, e, i, f }, { b, d, h, g } };   // top, bottom, -z, +z, -x, +x
		for (int32 q = 0; q < 6; q++, A += 60)
		{
			const int32* Q = Quads[q];
			PutTri(A, Pt[Q[0]], Pt[Q[1]], Pt[Q[2]], C, M);
			PutTri(A + 30, Pt[Q[0]], Pt[Q[2]], Pt[Q[3]], C, M);
		}
		return JSValueMakeUndefined(Ctx);
	}
	// __native_tri(list, at, p0x, p0y, p0z, p1x, p1y, p1z, p2x, p2y, p2z, r, g, b, material)
	JSValueRef NativeTri(JSContextRef Ctx, JSObjectRef, JSObjectRef, size_t Argc, const JSValueRef Argv[], JSValueRef*)
	{
		if (Argc < 15) return JSValueMakeUndefined(Ctx);
		float* A = BatchSpot(Ctx, Argv[0], Argv[1], 3);
		if (!A) return JSValueMakeUndefined(Ctx);
		double V[13];
		for (int32 k = 0; k < 13; k++) V[k] = JSValueToNumber(Ctx, Argv[k + 2], nullptr);
		PutTri(A, V, V + 3, V + 6, V + 9, V[12]);
		return JSValueMakeUndefined(Ctx);
	}

	JSValueRef NativeLog(JSContextRef Ctx, JSObjectRef, JSObjectRef, size_t Argc, const JSValueRef Argv[], JSValueRef*)
	{
		if (Argc > 0) UE_LOG(LogHeist, Log, TEXT("[game] %s"), *ValueToString(Ctx, Argv[0]));
		return JSValueMakeUndefined(Ctx);
	}
	JSValueRef NativeMeasure(JSContextRef Ctx, JSObjectRef, JSObjectRef, size_t Argc, const JSValueRef Argv[], JSValueRef*)
	{
		if (Argc < 4) return JSValueMakeNumber(Ctx, 0);
		const FString Str = ValueToString(Ctx, Argv[0]);
		CTFontRef Font = GetFont((int32)JSValueToNumber(Ctx, Argv[2], nullptr), (int32)JSValueToNumber(Ctx, Argv[3], nullptr), JSValueToNumber(Ctx, Argv[1], nullptr));
		CTLineRef Line = MakeLine(Str, Font);
		const double Wd = CTLineGetTypographicBounds(Line, nullptr, nullptr, nullptr);
		CFRelease(Line);
		return JSValueMakeNumber(Ctx, Wd);
	}
}

struct FHeistVM::FImpl
{
	JSGlobalContextRef Ctx = nullptr;
	JSObjectRef Global = nullptr, UE = nullptr, FnTick = nullptr, FnKey = nullptr, FnBlur = nullptr, FnCanvas = nullptr, FnGlows = nullptr, FnDeleted = nullptr;
	FCanvasTarget Hud;
	struct FImage { int32 Ver = -1; CGImageRef Img = nullptr; };
	TMap<int32, FImage> Images;

	bool Run(const FString& Code, const FString& Name, FString* OutResult, FString& OutError)
	{
		JSStringRef Src = MakeJS(Code), Url = MakeJS(Name);
		JSValueRef Exc = nullptr;
		JSValueRef R = JSEvaluateScript(Ctx, Src, nullptr, Url, 1, &Exc);
		JSStringRelease(Src); JSStringRelease(Url);
		if (Exc) { OutError = Describe(Exc, Name); return false; }
		if (OutResult) *OutResult = ValueToString(Ctx, R);
		return true;
	}
	FString Describe(JSValueRef Exc, const FString& Where)
	{
		FString Msg = ValueToString(Ctx, Exc);
		if (JSValueIsObject(Ctx, Exc))
		{
			JSObjectRef O = JSValueToObject(Ctx, Exc, nullptr);
			Msg += FString::Printf(TEXT(" (%s line %d)"), *Where, (int32)GetNum(Ctx, O, "line"));
			const FString Stack = ValueToString(Ctx, GetProp(Ctx, O, "stack"));
			if (!Stack.IsEmpty()) Msg += TEXT("\n") + Stack.Left(600);
		}
		return Msg;
	}
	JSObjectRef Fn(const char* Name)
	{
		JSObjectRef O = GetObj(Ctx, Global, Name);
		if (O) JSValueProtect(Ctx, O);
		return O;
	}

	// the picture of an off-screen canvas (the minimap), painted once and kept
	CGImageRef Image(int32 Id, int32 Ver)
	{
		FImage& I = Images.FindOrAdd(Id);
		if (I.Ver == Ver && I.Img) return I.Img;
		if (I.Img) { CGImageRelease(I.Img); I.Img = nullptr; }
		I.Ver = Ver;
		if (!FnCanvas) return nullptr;
		JSValueRef Args[1] = { JSValueMakeNumber(Ctx, Id) };
		JSValueRef R = JSObjectCallAsFunction(Ctx, FnCanvas, nullptr, 1, Args, nullptr);
		if (!R || !JSValueIsObject(Ctx, R)) return nullptr;
		JSObjectRef Canvas = JSValueToObject(Ctx, R, nullptr);
		JSObjectRef C2 = GetObj(Ctx, Canvas, "_ctx");
		if (!C2) return nullptr;
		int32 Len = 0;
		const double* Buf = TypedData<double>(Ctx, GetProp(Ctx, C2, "buf"), &Len);
		const int32 N = FMath::Min(Len, (int32)GetNum(Ctx, C2, "n"));
		FCanvasTarget Tmp;
		Tmp.Init((int32)GetNum(Ctx, Canvas, "width"), (int32)GetNum(Ctx, Canvas, "height"), GSpace, false);
		Replay(Tmp, Buf, N, [](int32) { return FString(); }, [](int32, int32) { return (CGImageRef)nullptr; });
		I.Img = CGBitmapContextCreateImage(Tmp.Ctx);
		Tmp.Free();
		if (Images.Num() > 24)          // old levels' minimaps
		{
			for (auto It = Images.CreateIterator(); It; ++It)
				if (It.Key() != Id) { if (It.Value().Img) CGImageRelease(It.Value().Img); It.RemoveCurrent(); }
			return Images.FindOrAdd(Id).Img;
		}
		return I.Img;
	}
};

FHeistVM::FHeistVM() : Impl(new FImpl) {}

FHeistVM::~FHeistVM()
{
	Impl->Hud.Free();
	for (auto& P : Impl->Images) if (P.Value.Img) CGImageRelease(P.Value.Img);
	if (Impl->Ctx) JSGlobalContextRelease(Impl->Ctx);
	delete Impl;
}

bool FHeistVM::Start(const FString& DataDir, FString& OutError)
{
	if (!GSpace) GSpace = CGColorSpaceCreateDeviceRGB();
	FString Prelude, Page, Glue;
	if (!FFileHelper::LoadFileToString(Prelude, *(DataDir / TEXT("prelude.js"))) ||
		!FFileHelper::LoadFileToString(Page, *(DataDir / TEXT("index.html"))) ||
		!FFileHelper::LoadFileToString(Glue, *(DataDir / TEXT("glue.js"))))
	{
		OutError = TEXT("Could not read the game files in ") + DataDir;
		return false;
	}
	// the game is the biggest <script> block of the web page
	FString Game;
	for (int32 At = 0;;)
	{
		const int32 Open = Page.Find(TEXT("<script"), ESearchCase::IgnoreCase, ESearchDir::FromStart, At);
		if (Open < 0) break;
		const int32 Start = Page.Find(TEXT(">"), ESearchCase::CaseSensitive, ESearchDir::FromStart, Open);
		const int32 Close = Start < 0 ? -1 : Page.Find(TEXT("</script>"), ESearchCase::IgnoreCase, ESearchDir::FromStart, Start);
		if (Close < 0) break;
		if (Close - Start - 1 > Game.Len()) Game = Page.Mid(Start + 1, Close - Start - 1);
		At = Close + 9;
	}
	if (Game.Len() < 1000) { OutError = TEXT("index.html has no game script in it"); return false; }

	Impl->Ctx = JSGlobalContextCreate(nullptr);
	Impl->Global = JSContextGetGlobalObject(Impl->Ctx);
	auto AddNative = [this](const char* Name, JSObjectCallAsFunctionCallback Cb)
	{
		JSStringRef S = JSStringCreateWithUTF8CString(Name);
		JSObjectSetProperty(Impl->Ctx, Impl->Global, S, JSObjectMakeFunctionWithCallback(Impl->Ctx, S, Cb), kJSPropertyAttributeNone, nullptr);
		JSStringRelease(S);
	};
	AddNative("__native_log", &NativeLog);
	AddNative("__native_measure", &NativeMeasure);
	AddNative("__native_box", &NativeBox);
	AddNative("__native_tri", &NativeTri);

	if (!Impl->Run(Prelude, TEXT("prelude.js"), nullptr, OutError)) return false;
	if (!Impl->Run(Game, TEXT("game"), nullptr, OutError)) return false;
	if (!Impl->Run(Glue, TEXT("glue.js"), nullptr, OutError)) return false;

	Impl->UE = Impl->Fn("__ue");
	Impl->FnTick = Impl->Fn("__ue_tick");
	Impl->FnKey = Impl->Fn("__ue_key");
	Impl->FnBlur = Impl->Fn("__ue_blur");
	Impl->FnCanvas = Impl->Fn("__ue_canvas");
	Impl->FnGlows = Impl->Fn("__ue_glows");
	Impl->FnDeleted = Impl->Fn("__ue_takeDeleted");
	if (!Impl->UE || !Impl->FnTick || !Impl->FnKey) { OutError = TEXT("The game script did not start properly"); return false; }

	Impl->Hud.Init(HUD_W, HUD_H, GSpace, true);
	return true;
}

bool FHeistVM::Tick(float Dt, FHeistFrame& Out)
{
	JSContextRef Ctx = Impl->Ctx;
	if (!Ctx || !Impl->FnTick) return false;
	JSValueRef Args[1] = { JSValueMakeNumber(Ctx, Dt) };
	JSValueRef Exc = nullptr;
	const double T0 = FPlatformTime::Seconds();
	JSObjectCallAsFunction(Ctx, Impl->FnTick, nullptr, 1, Args, &Exc);
	TimeScript = (FPlatformTime::Seconds() - T0) * 1000.0;
	if (Exc)
	{
		UE_LOG(LogHeist, Error, TEXT("Game script error: %s"), *Impl->Describe(Exc, TEXT("tick")));
		return false;
	}
	// floors the game threw away (a new level was loaded), so Unreal can free its copies
	Out.Deleted.Reset();
	if (Impl->FnDeleted)
	{
		JSValueRef R = JSObjectCallAsFunction(Ctx, Impl->FnDeleted, nullptr, 0, nullptr, nullptr);
		if (R && JSValueIsObject(Ctx, R))
		{
			JSObjectRef Arr = JSValueToObject(Ctx, R, nullptr);
			const int32 N = (int32)GetNum(Ctx, Arr, "length");
			for (int32 k = 0; k < N; k++) Out.Deleted.Add((int32)JSValueToNumber(Ctx, JSObjectGetPropertyAtIndex(Ctx, Arr, (unsigned)k, nullptr), nullptr));
		}
	}
	int32 Len = 0;
	const double* F = TypedData<double>(Ctx, GetProp(Ctx, Impl->UE, "F"), &Len);
	if (!F || Len < 120) return false;
	auto V3 = [F](int32 i) { return FVector3f((float)F[i], (float)F[i + 1], (float)F[i + 2]); };
	Out.State = (int32)F[0]; Out.Area = (int32)F[1]; Out.Level = (int32)F[2];
	Out.Eye = V3(3); Out.Dir = V3(6);
	Out.Ambient = (float)F[9]; Out.Torch = (float)F[10];
	Out.Fog = V3(11); Out.FogD = (float)F[14];
	Out.SunDir = V3(15); Out.SunCol = V3(18); Out.Clear = V3(21);
	for (int32 k = 0; k < 4; k++)
	{
		Out.Lights[k].Pos = V3(24 + k * 4);
		Out.Lights[k].Radius = (float)F[27 + k * 4];
		Out.Lights[k].Color = V3(40 + k * 3);
	}
	const int32 NumDraws = FMath::Clamp((int32)F[52], 0, 8);
	const int32 HudN = (int32)F[109], NumSounds = (int32)F[111];
	Out.Time = (float)F[112]; Out.NumLoot = (int32)F[113]; Out.LootCount = (int32)F[114]; Out.Hp = (int32)F[115];
	Out.Draws.Reset();
	static const char* DrawNames[8] = { "d0", "d1", "d2", "d3", "d4", "d5", "d6", "d7" };
	for (int32 k = 0; k < NumDraws; k++)
	{
		const double* D = F + 53 + k * 7;
		FHeistDraw Draw;
		Draw.BufId = (int32)D[0]; Draw.Ver = (int32)D[1]; Draw.NumVerts = (int32)D[2]; Draw.Alpha = (float)D[3];
		Draw.Layer = (int32)D[4]; Draw.bBlend = D[5] != 0; Draw.bStatic = D[6] != 0;
		int32 DataLen = 0;
		Draw.Data = TypedData<float>(Ctx, GetProp(Ctx, Impl->UE, DrawNames[k]), &DataLen);
		if (Draw.Data && DataLen >= Draw.NumVerts * 10 && Draw.NumVerts > 0) Out.Draws.Add(Draw);
	}
	Out.Sounds.Reset();
	if (NumSounds > 0)
	{
		int32 SLen = 0;
		const double* S = TypedData<double>(Ctx, GetProp(Ctx, Impl->UE, "sndBuf"), &SLen);
		for (int32 k = 0; S && k < NumSounds && (k + 1) * 7 <= SLen; k++)
		{
			FHeistSound Snd;
			Snd.Kind = (int32)S[k * 7]; Snd.Freq = (float)S[k * 7 + 1]; Snd.Dur = (float)S[k * 7 + 2]; Snd.Wave = (int32)S[k * 7 + 3];
			Snd.Vol = (float)S[k * 7 + 4]; Snd.To = (float)S[k * 7 + 5]; Snd.Delay = (float)S[k * 7 + 6];
			Out.Sounds.Add(Snd);
		}
	}

	Out.Events.Reset(); Out.Bullets.Reset();
	{
		const int32 NumEv = (int32)F[117], NumBul = (int32)F[118];
		Out.GridVer = (int32)F[119];
		int32 ELen = 0, BLen = 0;
		const double* E = NumEv > 0 ? TypedData<double>(Ctx, GetProp(Ctx, Impl->UE, "ev"), &ELen) : nullptr;
		for (int32 k = 0; E && k < NumEv && (k + 1) * 10 <= ELen; k++)
		{
			FHeistFrame::FEvent Ev;
			Ev.Type = (int32)E[k * 10];
			for (int32 j = 0; j < 8; j++) Ev.A[j] = (float)E[k * 10 + 1 + j];
			Out.Events.Add(Ev);
		}
		const double* B = NumBul > 0 ? TypedData<double>(Ctx, GetProp(Ctx, Impl->UE, "bul"), &BLen) : nullptr;
		for (int32 k = 0; B && k < NumBul && (k + 1) * 4 <= BLen; k++)
			Out.Bullets.Add(FVector4f((float)B[k * 4], (float)B[k * 4 + 1], (float)B[k * 4 + 2], (float)B[k * 4 + 3]));
	}

	// paint the HUD
	int32 HudLen = 0;
	const double* HudBuf = TypedData<double>(Ctx, GetProp(Ctx, Impl->UE, "hudBuf"), &HudLen);
	JSObjectRef Strs = GetObj(Ctx, Impl->UE, "hudStrs");
	const double T1 = FPlatformTime::Seconds();
	HudOps = HudN;
	Replay(Impl->Hud, HudBuf, FMath::Min(HudN, HudLen),
		[&](int32 Idx) { return Strs ? ValueToString(Ctx, JSObjectGetPropertyAtIndex(Ctx, Strs, (unsigned)Idx, nullptr)) : FString(); },
		[&](int32 Id, int32 Ver) { return Impl->Image(Id, Ver); });
	TimePaint = (FPlatformTime::Seconds() - T1) * 1000.0;

	return true;
}

void FHeistVM::Key(bool bDown, const FString& KeyName, bool bRepeat)
{
	if (!Impl->Ctx || !Impl->FnKey) return;
	JSStringRef S = MakeJS(KeyName);
	JSValueRef Args[3] = { JSValueMakeBoolean(Impl->Ctx, bDown), JSValueMakeString(Impl->Ctx, S), JSValueMakeBoolean(Impl->Ctx, bRepeat) };
	JSValueRef Exc = nullptr;
	JSObjectCallAsFunction(Impl->Ctx, Impl->FnKey, nullptr, 3, Args, &Exc);
	JSStringRelease(S);
	if (Exc) UE_LOG(LogHeist, Error, TEXT("Game script error: %s"), *Impl->Describe(Exc, TEXT("key")));
}

void FHeistVM::Blur()
{
	if (Impl->Ctx && Impl->FnBlur) JSObjectCallAsFunction(Impl->Ctx, Impl->FnBlur, nullptr, 0, nullptr, nullptr);
}

FString FHeistVM::Eval(const FString& Code)
{
	if (!Impl->Ctx) return FString();
	FString Result, Error;
	if (!Impl->Run(Code, TEXT("eval"), &Result, Error)) return TEXT("ERROR: ") + Error;
	return Result;
}

int32 FHeistVM::Glows(TArray<float>& Out)
{
	Out.Reset();
	if (!Impl->Ctx || !Impl->FnGlows) return 0;
	JSValueRef R = JSObjectCallAsFunction(Impl->Ctx, Impl->FnGlows, nullptr, 0, nullptr, nullptr);
	const int32 N = R ? (int32)JSValueToNumber(Impl->Ctx, R, nullptr) : 0;
	int32 Len = 0;
	const double* G = TypedData<double>(Impl->Ctx, GetProp(Impl->Ctx, Impl->UE, "glow"), &Len);
	if (!G) return 0;
	const int32 Count = FMath::Min(N, Len / 7);
	Out.SetNumUninitialized(Count * 7);
	for (int32 k = 0; k < Count * 7; k++) Out[k] = (float)G[k];
	return Count;
}

bool FHeistVM::Grid(TArray<uint8>& Out, int32& W, int32& H)
{
	Out.Reset(); W = H = 0;
	if (!Impl->Ctx || !Impl->UE) return false;
	W = (int32)GetNum(Impl->Ctx, Impl->UE, "gridW"); H = (int32)GetNum(Impl->Ctx, Impl->UE, "gridH");
	int32 Len = 0;
	const double* G = TypedData<double>(Impl->Ctx, GetProp(Impl->Ctx, Impl->UE, "grid"), &Len);
	if (!G || W <= 0 || H <= 0 || Len < W * H) return false;
	Out.SetNumUninitialized(W * H);
	for (int32 k = 0; k < W * H; k++) Out[k] = (uint8)G[k];
	return true;
}

const uint8* FHeistVM::HudPixels() const { return Impl->Hud.Pixels.GetData(); }
int32 FHeistVM::HudWidth() const { return Impl->Hud.W; }
int32 FHeistVM::HudHeight() const { return Impl->Hud.H; }
