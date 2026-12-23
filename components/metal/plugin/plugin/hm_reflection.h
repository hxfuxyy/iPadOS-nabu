static MTLDataType
hm_data_type(const char *name)
{
	static const struct { const char *name; MTLDataType first; } scalars[] = {
		{ "float", MTLDataTypeFloat }, { "half", MTLDataTypeHalf }, { "int", MTLDataTypeInt }, { "uint", MTLDataTypeUInt },
		{ "short", MTLDataTypeShort }, { "ushort", MTLDataTypeUShort }, { "char", MTLDataTypeChar },
		{ "uchar", MTLDataTypeUChar }, { "bool", MTLDataTypeBool },
	};
	if (strncmp(name, "packed_", 7) == 0) name += 7;
	for (unsigned i = 0; i < sizeof(scalars) / sizeof(scalars[0]); i++) {
		const size_t n = strlen(scalars[i].name);
		const char *rest = name + n;

		if (strncmp(name, scalars[i].name, n) != 0) continue;
		if (*rest == '\0') return scalars[i].first;
		if (rest[0] < '2' || rest[0] > '4') continue;
		if (rest[1] == '\0') return scalars[i].first + (unsigned)(rest[0] - '1');
		if (rest[1] == 'x' && rest[2] >= '2' && rest[2] <= '4' && rest[3] == '\0' && i < 2) {
			return scalars[i].first + 4 + 3 * (unsigned)(rest[0] - '2') + (unsigned)(rest[2] - '2');
		}
	}
	if (strncmp(name, "texture", 7) == 0 || strncmp(name, "depth", 5) == 0) return MTLDataTypeTexture;
	if (strcmp(name, "sampler") == 0) return MTLDataTypeSampler;
	return MTLDataTypeStruct;
}

@class HakiosMetalStructType;

@interface HakiosMetalArrayType : MTLArrayType {
@public
	MTLDataType _element;
	NSUInteger _length, _step;
	HakiosMetalStructType *_structure;
}
@end

@interface HakiosMetalStructMember : MTLStructMember {
@public
	NSString *_title;
	NSUInteger _at;
	MTLDataType _kind;
	HakiosMetalStructType *_structure;
	HakiosMetalArrayType *_array;
}
@end

@interface HakiosMetalStructType : MTLStructType {
@public
	NSArray *_list;
}
@end

@implementation HakiosMetalArrayType
- (MTLDataType)dataType { return MTLDataTypeArray; }
- (MTLDataType)elementType { return _element; }
- (NSUInteger)arrayLength { return _length; }
- (NSUInteger)stride { return _step; }
- (NSUInteger)argumentIndexStride { return 0; }
- (MTLStructType *)elementStructType { return (MTLStructType *)_structure; }
- (MTLArrayType *)elementArrayType { return nil; }
- (MTLTextureReferenceType *)elementTextureReferenceType { return nil; }
- (MTLPointerType *)elementPointerType { return nil; }
- (void)dealloc
{
	[_structure release];
	[super dealloc];
}
@end

@implementation HakiosMetalStructMember
- (NSString *)name { return _title; }
- (NSUInteger)offset { return _at; }
- (MTLDataType)dataType { return _array != nil ? MTLDataTypeArray : _kind; }
- (NSUInteger)argumentIndex { return 0; }
- (MTLStructType *)structType { return _array == nil ? (MTLStructType *)_structure : nil; }
- (MTLArrayType *)arrayType { return _array; }
- (MTLTextureReferenceType *)textureReferenceType { return nil; }
- (MTLPointerType *)pointerType { return nil; }
- (void)dealloc
{
	[_title release];
	[_structure release];
	[_array release];
	[super dealloc];
}
@end

@implementation HakiosMetalStructType
- (MTLDataType)dataType { return MTLDataTypeStruct; }
- (NSArray *)members { return _list; }
- (MTLStructMember *)memberByName:(NSString *)name
{
	for (HakiosMetalStructMember *m in _list) {
		if ([[m name] isEqualToString:name]) return m;
	}
	return nil;
}
- (void)dealloc
{
	[_list release];
	[super dealloc];
}
@end

static HakiosMetalStructType *
hm_struct_type(const hakios_metal_argument *a, unsigned count, unsigned *at, int depth)
{
	if (*at >= count || a[*at].kind != 4 || a[*at].depth != depth) return nil;
	NSMutableArray *list = [[NSMutableArray alloc] init];
	while (*at < count && a[*at].kind == 4 && a[*at].depth == depth) {
		const hakios_metal_argument *me = &a[(*at)++];
		HakiosMetalStructMember *m = [[HakiosMetalStructMember alloc] init];

		m->_title = [[NSString alloc] initWithUTF8String:me->name];
		m->_at = me->offset;
		m->_kind = hm_data_type(me->type);
		m->_structure = hm_struct_type(a, count, at, depth + 1);
		if (me->count != 0) {
			m->_array = [[HakiosMetalArrayType alloc] init];
			m->_array->_element = m->_kind;
			m->_array->_length = me->count;
			m->_array->_step = me->size;
			m->_array->_structure = [m->_structure retain];
		}
		[list addObject:m];
		[m release];
	}
	HakiosMetalStructType *type = [[HakiosMetalStructType alloc] init];
	type->_list = list;
	return type;
}

@interface HakiosMetalArgument : MTLArgument {
@public
	hakios_metal_argument _what;
	NSString *_title;
	HakiosMetalStructType *_structure;
}
@end

@implementation HakiosMetalArgument
- (NSString *)name { return _title; }
- (NSUInteger)type { return (NSUInteger)_what.kind; }
- (MTLArgumentAccess)access
{
	return !_what.writes ? MTLArgumentAccessReadOnly : _what.reads ? MTLArgumentAccessReadWrite : MTLArgumentAccessWriteOnly;
}
- (NSUInteger)index { return _what.index; }
- (BOOL)isActive { return YES; }
- (BOOL)isUsed { return YES; }
- (BOOL)isArgument { return YES; }
- (NSUInteger)arrayLength { return _what.count > 1 ? _what.count : 0; }
- (NSUInteger)bufferAlignment { return _what.align; }
- (NSUInteger)bufferDataSize { return _what.size; }
- (MTLDataType)bufferDataType { return hm_data_type(_what.type); }
- (MTLStructType *)bufferStructType { return (MTLStructType *)_structure; }
- (MTLPointerType *)bufferPointerType { return nil; }
- (NSUInteger)threadgroupMemoryAlignment { return _what.align; }
- (NSUInteger)threadgroupMemoryDataSize { return _what.size; }
- (MTLTextureType)textureType
{
	static const struct { const char *name; MTLTextureType type; } types[] = {
		{ "1d_array", MTLTextureType1DArray }, { "1d", MTLTextureType1D }, { "2d_ms_array", MTLTextureType2DMultisampleArray },
		{ "2d_ms", MTLTextureType2DMultisample }, { "2d_array", MTLTextureType2DArray }, { "2d", MTLTextureType2D },
		{ "3d", MTLTextureType3D }, { "cube_array", MTLTextureTypeCubeArray }, { "cube", MTLTextureTypeCube },
		{ "_buffer", MTLTextureTypeTextureBuffer },
	};
	const char *at = strstr(_what.type, "texture");

	at = at != NULL ? at + 7 : (at = strstr(_what.type, "depth")) != NULL ? at + 5 : "";
	for (unsigned i = 0; i < sizeof(types) / sizeof(types[0]); i++) {
		if (strncmp(at, types[i].name, strlen(types[i].name)) == 0) return types[i].type;
	}
	return MTLTextureType2D;
}
- (MTLDataType)textureDataType
{
	const char *open = strrchr(_what.type, '<');
	char scalar[16] = "float";

	if (open != NULL) sscanf(open + 1, "%15[a-z]", scalar);
	return hm_data_type(scalar);
}
- (BOOL)isDepthTexture { return strstr(_what.type, "depth") != NULL; }
- (void)dealloc
{
	[_title release];
	[_structure release];
	[super dealloc];
}
@end

static NSArray *
hm_arguments(NSData *air)
{
	NSMutableArray *list = [NSMutableArray array];
	unsigned count = [air length] != 0 ? hakios_metal_arguments([air bytes], [air length], NULL, 0) : 0;
	hakios_metal_argument *a = count != 0 ? calloc(count, sizeof(*a)) : NULL;

	if (a == NULL) return list;
	hakios_metal_arguments([air bytes], [air length], a, count);
	for (unsigned i = 0; i < count;) {
		HakiosMetalArgument *one = [[HakiosMetalArgument alloc] init];

		one->_what = a[i];
		one->_title = [[NSString alloc] initWithUTF8String:a[i].name];
		i++;
		one->_structure = hm_struct_type(a, count, &i, 1);
		while (i < count && a[i].kind == 4) i++;
		[list addObject:one];
		[one release];
	}
	free(a);
	return list;
}

@interface HakiosMetalRenderReflection : MTLRenderPipelineReflection {
@public
	NSArray *_vertex, *_fragment;
}
@end

@implementation HakiosMetalRenderReflection
- (NSArray *)vertexArguments { return _vertex; }
- (NSArray *)fragmentArguments { return _fragment; }
- (NSArray *)tileArguments { return [NSArray array]; }
- (NSArray *)vertexBindings { return _vertex; }
- (NSArray *)fragmentBindings { return _fragment; }
- (NSArray *)tileBindings { return [NSArray array]; }
- (NSArray *)objectBindings { return [NSArray array]; }
- (NSArray *)meshBindings { return [NSArray array]; }
- (void)dealloc
{
	[_vertex release];
	[_fragment release];
	[super dealloc];
}
@end

@interface HakiosMetalComputeReflection : MTLComputePipelineReflection {
@public
	NSArray *_list;
}
@end

@implementation HakiosMetalComputeReflection
- (NSArray *)arguments { return _list; }
- (NSArray *)bindings { return _list; }
- (void)dealloc
{
	[_list release];
	[super dealloc];
}
@end

static id
hm_render_reflection(MTLRenderPipelineDescriptor *descriptor)
{
	HakiosMetalRenderReflection *r = [[HakiosMetalRenderReflection alloc] init];
	id vs = [descriptor vertexFunction], fs = [descriptor fragmentFunction];

	r->_vertex = [hm_arguments(vs != nil ? hm_bitcode_for(vs, [descriptor label], YES) : nil) retain];
	r->_fragment = [hm_arguments(fs != nil ? hm_bitcode_for(fs, [descriptor label], NO) : nil) retain];
	return [r autorelease];
}

static id
hm_compute_reflection(id function)
{
	HakiosMetalComputeReflection *r = [[HakiosMetalComputeReflection alloc] init];

	r->_list = [hm_arguments(function != nil ? hm_bitcode_for(function, nil, NO) : nil) retain];
	return [r autorelease];
}
