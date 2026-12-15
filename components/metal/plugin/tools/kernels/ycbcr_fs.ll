source_filename = "ycbcr_fs"
target datalayout = "e-p:64:64:64-i1:8:8-i8:8:8-i16:16:16-i32:32:32-i64:64:64-f32:32:32-f64:64:64-v16:16:16-v24:32:32-v32:32:32-v48:64:64-v64:64:64-v96:128:128-v128:128:128-v192:256:256-v256:256:256-v512:512:512-v1024:1024:1024-n8:16:32"
target triple = "air64-apple-ios16.5.0"

declare { <4 x float>, i8 } @air.read_texture_2d.v4f32(ptr addrspace(1), <2 x i32>, i32, i32)

define <4 x float> @ycbcr_fs(<4 x float> %pos, ptr addrspace(1) %luma, ptr addrspace(1) %chroma, ptr addrspace(2) %params) local_unnamed_addr {
  %px = extractelement <4 x float> %pos, i32 0
  %py = extractelement <4 x float> %pos, i32 1
  %x = fptoui float %px to i32
  %y = fptoui float %py to i32
  %xy0 = insertelement <2 x i32> undef, i32 %x, i32 0
  %xy = insertelement <2 x i32> %xy0, i32 %y, i32 1
  %rl = tail call { <4 x float>, i8 } @air.read_texture_2d.v4f32(ptr addrspace(1) %luma, <2 x i32> %xy, i32 0, i32 0)
  %vl = extractvalue { <4 x float>, i8 } %rl, 0
  %Y = extractelement <4 x float> %vl, i32 0

  %plim = getelementptr inbounds i8, ptr addrspace(2) %params, i64 48
  %lim = load <4 x i32>, ptr addrspace(2) %plim, align 16
  %max_cx = extractelement <4 x i32> %lim, i32 0
  %max_cy = extractelement <4 x i32> %lim, i32 1
  %cx0 = lshr i32 %x, 1
  %cy0 = lshr i32 %y, 1
  %cx_gt = icmp ugt i32 %cx0, %max_cx
  %cy_gt = icmp ugt i32 %cy0, %max_cy
  %cx = select i1 %cx_gt, i32 %max_cx, i32 %cx0
  %cy = select i1 %cy_gt, i32 %max_cy, i32 %cy0
  %cxy0 = insertelement <2 x i32> undef, i32 %cx, i32 0
  %cxy = insertelement <2 x i32> %cxy0, i32 %cy, i32 1
  %rc = tail call { <4 x float>, i8 } @air.read_texture_2d.v4f32(ptr addrspace(1) %chroma, <2 x i32> %cxy, i32 0, i32 0)
  %vc = extractvalue { <4 x float>, i8 } %rc, 0
  %U = extractelement <4 x float> %vc, i32 0
  %V = extractelement <4 x float> %vc, i32 1

  %m0 = load <4 x float>, ptr addrspace(2) %params, align 16
  %pm1 = getelementptr inbounds i8, ptr addrspace(2) %params, i64 16
  %m1 = load <4 x float>, ptr addrspace(2) %pm1, align 16
  %pm2 = getelementptr inbounds i8, ptr addrspace(2) %params, i64 32
  %m2 = load <4 x float>, ptr addrspace(2) %pm2, align 16

  %m0x = extractelement <4 x float> %m0, i32 0
  %m0y = extractelement <4 x float> %m0, i32 1
  %m0z = extractelement <4 x float> %m0, i32 2
  %m0w = extractelement <4 x float> %m0, i32 3
  %r0 = fmul float %m0x, %Y
  %r1 = fmul float %m0y, %U
  %r2 = fmul float %m0z, %V
  %r3 = fadd float %r0, %r1
  %r4 = fadd float %r2, %m0w
  %r5 = fadd float %r3, %r4
  %rlo = fcmp olt float %r5, 0.000000e+00
  %r6 = select i1 %rlo, float 0.000000e+00, float %r5
  %rhi = fcmp ogt float %r6, 1.000000e+00
  %r = select i1 %rhi, float 1.000000e+00, float %r6

  %m1x = extractelement <4 x float> %m1, i32 0
  %m1y = extractelement <4 x float> %m1, i32 1
  %m1z = extractelement <4 x float> %m1, i32 2
  %m1w = extractelement <4 x float> %m1, i32 3
  %g0 = fmul float %m1x, %Y
  %g1 = fmul float %m1y, %U
  %g2 = fmul float %m1z, %V
  %g3 = fadd float %g0, %g1
  %g4 = fadd float %g2, %m1w
  %g5 = fadd float %g3, %g4
  %glo = fcmp olt float %g5, 0.000000e+00
  %g6 = select i1 %glo, float 0.000000e+00, float %g5
  %ghi = fcmp ogt float %g6, 1.000000e+00
  %g = select i1 %ghi, float 1.000000e+00, float %g6

  %m2x = extractelement <4 x float> %m2, i32 0
  %m2y = extractelement <4 x float> %m2, i32 1
  %m2z = extractelement <4 x float> %m2, i32 2
  %m2w = extractelement <4 x float> %m2, i32 3
  %b0 = fmul float %m2x, %Y
  %b1 = fmul float %m2y, %U
  %b2 = fmul float %m2z, %V
  %b3 = fadd float %b0, %b1
  %b4 = fadd float %b2, %m2w
  %b5 = fadd float %b3, %b4
  %blo = fcmp olt float %b5, 0.000000e+00
  %b6 = select i1 %blo, float 0.000000e+00, float %b5
  %bhi = fcmp ogt float %b6, 1.000000e+00
  %b = select i1 %bhi, float 1.000000e+00, float %b6

  %o0 = insertelement <4 x float> <float 0.000000e+00, float 0.000000e+00, float 0.000000e+00, float 1.000000e+00>, float %r, i32 0
  %o1 = insertelement <4 x float> %o0, float %g, i32 1
  %o2 = insertelement <4 x float> %o1, float %b, i32 2
  ret <4 x float> %o2
}

!air.version = !{!0}
!air.language_version = !{!1}
!air.fragment = !{!2}

!0 = !{i32 2, i32 5, i32 0}
!1 = !{!"Metal", i32 3, i32 0, i32 0}
!2 = !{ptr @ycbcr_fs, !3, !5}
!3 = !{!4}
!4 = !{!"air.render_target", i32 0, i32 0, !"air.arg_type_name", !"float4"}
!5 = !{!6, !7, !8, !9}
!6 = !{i32 0, !"air.position", !"air.center", !"air.no_perspective", !"air.arg_type_name", !"float4", !"air.arg_name", !"pos"}
!7 = !{i32 1, !"air.texture", !"air.location_index", i32 0, i32 1, !"air.read", !"air.arg_type_name", !"texture2d<float, read>", !"air.arg_name", !"luma"}
!8 = !{i32 2, !"air.texture", !"air.location_index", i32 1, i32 1, !"air.read", !"air.arg_type_name", !"texture2d<float, read>", !"air.arg_name", !"chroma"}
!9 = !{i32 3, !"air.buffer", !"air.buffer_size", i32 64, !"air.location_index", i32 0, i32 1, !"air.read", !"air.address_space", i32 2, !"air.arg_type_size", i32 64, !"air.arg_type_align_size", i32 16, !"air.arg_type_name", !"Params", !"air.arg_name", !"params"}
