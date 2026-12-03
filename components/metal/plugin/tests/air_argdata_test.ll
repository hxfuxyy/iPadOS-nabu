target datalayout = "e-p:64:64:64-i1:8:8-i8:8:8-i16:16:16-i32:32:32-i64:64:64-f32:32:32-f64:64:64-v16:16:16-v24:32:32-v32:32:32-v48:64:64-v64:64:64-v96:128:128-v128:128:128-v192:256:256-v256:256:256-v512:512:512-v1024:1024:1024-n8:16:32"
target triple = "air64-apple-ios16.5.0"

%"struct.metal::texture2d" = type { ptr addrspace(1) }
%struct.Inner = type <{ i32, [12 x i8], <4 x float> }>
%struct.Set = type { %"struct.metal::texture2d", %"struct.metal::texture2d", %struct.Inner }

declare ptr addrspace(2) @air.get_read_sampler()
declare { <4 x half>, i8 } @air.read_texture_2d.i16.v4f16(ptr addrspace(1), ptr addrspace(2), <2 x i16>, <2 x i16>, i16, i32)

define void @argdata(ptr addrspace(2) %set, ptr addrspace(1) %out, i32 %gid) {
entry:
  %texp = getelementptr inbounds %struct.Set, ptr addrspace(2) %set, i64 0, i32 1
  %tex = load ptr addrspace(1), ptr addrspace(2) %texp, align 8
  %pix = getelementptr inbounds %struct.Set, ptr addrspace(2) %set, i64 0, i32 2
  %kind = load i32, ptr addrspace(2) %pix, align 4
  %scalep = getelementptr inbounds %struct.Inner, ptr addrspace(2) %pix, i64 0, i32 2
  %scale = load <4 x float>, ptr addrspace(2) %scalep, align 16
  %sampler = call ptr addrspace(2) @air.get_read_sampler()
  %sample = call { <4 x half>, i8 } @air.read_texture_2d.i16.v4f16(ptr addrspace(1) %tex, ptr addrspace(2) %sampler, <2 x i16> zeroinitializer, <2 x i16> zeroinitializer, i16 0, i32 1)
  %color = extractvalue { <4 x half>, i8 } %sample, 0
  %wide = fpext <4 x half> %color to <4 x float>
  %scaled = fmul <4 x float> %wide, %scale
  store <4 x float> %scaled, ptr addrspace(1) %out, align 16
  %tail = getelementptr inbounds i8, ptr addrspace(1) %out, i64 16
  store i32 %kind, ptr addrspace(1) %tail, align 4
  ret void
}

!air.version = !{!0}
!air.language_version = !{!1}
!air.kernel = !{!2}
!0 = !{i32 2, i32 5, i32 0}
!1 = !{!"Metal", i32 3, i32 0, i32 0}
!2 = !{ptr @argdata, !3, !4}
!3 = !{}
!4 = !{!5, !13, !14}
!5 = !{i32 0, !"air.indirect_buffer", !"air.buffer_size", i32 48, !"air.location_index", i32 1, i32 1, !"air.read", !"air.address_space", i32 2, !"air.struct_type_info", !6, !"air.arg_type_size", i32 48, !"air.arg_type_align_size", i32 16, !"air.arg_type_name", !"Set", !"air.arg_name", !"set"}
!6 = !{i32 0, i32 8, i32 0, !"texture2d<half, sample>", !"plane0", !"air.indirect_argument", !7, i32 8, i32 8, i32 0, !"texture2d<half, sample>", !"plane1", !"air.indirect_argument", !8, !"air.struct_type_info", !9, i32 16, i32 32, i32 0, !"Inner", !"pix", !"air.indirect_argument", i32 3}
!7 = !{i32 0, !"air.texture", !"air.location_index", i32 1, i32 1, !"air.sample", !"air.arg_type_name", !"texture2d<half, sample>", !"air.arg_name", !"plane0"}
!8 = !{i32 1, !"air.texture", !"air.location_index", i32 2, i32 1, !"air.sample", !"air.arg_type_name", !"texture2d<half, sample>", !"air.arg_name", !"plane1"}
!9 = !{i32 0, i32 4, i32 0, !"uint", !"kind", !"air.indirect_argument", !10, i32 16, i32 16, i32 0, !"float4", !"scale", !"air.indirect_argument", !11}
!10 = !{i32 0, !"air.indirect_constant", !"air.location_index", i32 0, i32 1, !"air.arg_type_name", !"uint", !"air.arg_name", !"kind"}
!11 = !{i32 1, !"air.indirect_constant", !"air.location_index", i32 1, i32 1, !"air.arg_type_name", !"float4", !"air.arg_name", !"scale"}
!13 = !{i32 1, !"air.buffer", !"air.location_index", i32 0, i32 1, !"air.read_write", !"air.address_space", i32 1, !"air.arg_type_size", i32 32, !"air.arg_type_align_size", i32 16, !"air.arg_type_name", !"float4", !"air.arg_name", !"out"}
!14 = !{i32 2, !"air.thread_position_in_grid", !"air.arg_type_name", !"uint", !"air.arg_name", !"gid"}
