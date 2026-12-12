
#define MARSHAL_MINIMUM_MEMBER_SIZE 4

extern void marshal_generated_conversion(uint8 *read, uint8 *write, uint8 types, size_t vector);
extern void marshal_generated_conversion_read(uint8 *read, uint8 *write, uint8 types, size_t vector);
extern void marshal_generated_conversion_write(uint8 *read, uint8 *write, uint8 types, size_t vector);
extern void marshal_generated_conversion_read_write(uint8 *read, uint8 *write, uint8 types, size_t vector);
extern void marshal_generated_conversion_real(uint8 *read, uint8 *write, uint8 types, size_t vector, double mult, double add);
extern void marshal_generated_conversion_read_real(uint8 *read, uint8 *write, uint8 types, size_t vector, double mult, double add);
extern void marshal_generated_conversion_write_real(uint8 *read, uint8 *write, uint8 types, size_t vector, double mult, double add);
extern void marshal_generated_conversion_read_write_real(uint8 *read, uint8 *write, uint8 types, size_t vector, double mult, double add);
extern void marshal_generated_conversion_integer(uint8 *read, uint8 *write, uint8 types, size_t vector, uint64 mult, uint64 divide, uint64 add, uint64 subtract, uint64 second_mult, uint64 second_div);
extern void marshal_generated_conversion_read_integer(uint8 *read, uint8 *write, uint8 types, size_t vector, uint64 mult, uint64 divide, uint64 add, uint64 subtract, uint64 second_mult, uint64 second_div);
extern void marshal_generated_conversion_write_integer(uint8 *read, uint8 *write, uint8 types, size_t vector, uint64 mult, uint64 divide, uint64 add, uint64 subtract, uint64 second_mult, uint64 second_div);
extern void marshal_generated_conversion_read_write_integer(uint8 *read, uint8 *write, uint8 types, size_t vector, uint64 mult, uint64 divide, uint64 add, uint64 subtract, uint64 second_mult, uint64 second_div);

#ifndef MARSHAL_GEN_CONVERT

#ifdef MARSHAL_LITTLE_ENDIAN

#define marshal_generated_conversion_read					marshal_generated_conversion
#define marshal_generated_conversion_write					marshal_generated_conversion
#define marshal_generated_conversion_read_write				marshal_generated_conversion

#define marshal_generated_conversion_read_real				marshal_generated_conversion_real
#define marshal_generated_conversion_write_real				marshal_generated_conversion_real
#define marshal_generated_conversion_read_write_real		marshal_generated_conversion_real

#define marshal_generated_conversion_read_integer			marshal_generated_conversion_integer
#define marshal_generated_conversion_write_integer			marshal_generated_conversion_integer
#define marshal_generated_conversion_read_write_integer		marshal_generated_conversion_integer

#endif 
#endif

extern float marshal_code_gen_randf(uint32 index);
extern uint marshal_code_gen_randi(uint32 index);

typedef enum{
	MARSHAL_BT_STRUCT = 0x0,
	MARSHAL_BT_UNION = 0x1,
	MARSHAL_BT_ENUM_ORDERD = 0x2,
	MARSHAL_BT_ENUM_UNORDERD = 0x3,
	MARSHAL_BT_END_OF_HEADER = MARSHAL_BT_ENUM_UNORDERD,
	MARSHAL_BT_ALLOCATION = 0x4,
	MARSHAL_BT_COUNT
}MarshalBlockType;

#define MARSHAL_CONTROL_MASK 0x7

typedef enum{
	MARSHAL_MLO_CONTROL = 0x0, // 3 bits  
	MARSHAL_MLO_INDIRECTION = 0x0, // 1 bit
	MARSHAL_MLO_UNIT_SIZE = 0x0, // 1 bit
	MARSHAL_MLO_TYPE_LOW = 0x0, // 3 bits
	MARSHAL_MLO_TYPE_HIGH = 0x1, // 8 bits
	MARSHAL_MLO_HEADER_SIZE = 0x2, // how big is the member.
	MARSHAL_MLO_DATA_SIZE = 0x3,
	MARSHAL_MLO_UNIT_START = 0x4, // 8 or 32 bits depedning on MARSHAL_MLO_UNIT_SIZE
	MARSHAL_MLO_NAME_START = 0x5,
}MarshalMemberLayoutOffset;


#define MARSHAL_MEMBER_CONTROL_TYPE_SHIFT 0x3
#define MARSHAL_MEMBER_CONTROL_TYPE_MASK 0x1F
#define MARSHAL_MEMBER_INDIRECTION_MASK 0x08
#define MARSHAL_MEMBER_UNIT_MASK 0x10

#define MARSHAL_STRUCT_CONTROL_SIZE_SHIFT 0x3

#define MARSHAL_MEMBER_MIN_HEADER_SIZE 6
#define MARSHAL_MEMBER_MAX_HEADER_SIZE (MARSHAL_MEMBER_MIN_HEADER_SIZE + 256)
#define MARSHAL_TYPE_SELECT_LARGE 18

#define MARSHAL_HEADER_SIGNATURE_SIZE 16

#define MARSHAL_ALIGN_TO(position, alignment) (((position) + (alignment) - 1) & ~((alignment) - 1))
#define MARSHAL_ALIGN_TO_MINUS_ONE(position, alignment) (((position) + (alignment)) & ~(alignment))

extern const size_t marshal_type_size[64];
extern const size_t marshal_type_shift[64];
extern const size_t marshal_type_alignment_minus_one[64];

typedef struct{
	size_t offset;
	uint32 id;
}MarshalCache;


typedef struct MarshalMemoryInsertHead{
	struct MarshalMemoryInsertHead *next;
	size_t size;
	size_t start;
	size_t end;
	size_t allocated;
}MarshalMemoryInsertHead;

typedef struct MarshalPoolHeader{
	struct MarshalPoolHeader *next;
	uint32 allocated; // highest bit set means do not free
	uint32 used;
}MarshalPoolHeader;

typedef struct{
	MarshalMemoryInsertHead *inserts;
	uint8 *base_pointer;
	size_t base_size;
	size_t base_allocated;
	size_t size;
}MarshalHandleSection;

typedef enum{
	MARSHAL_HF_UPDATED_HEADER = (1 << 0), /* the header has been updated */
	MARSHAL_HF_UPDATED_DATA = (1 << 1), /* the data has been updated */
	MARSHAL_HF_STATIC_HEADER = (1 << 2), /* the header can not change and is read only */
	MARSHAL_HF_STATIC_DATA = (1 << 3),/* the data can not change and is read only */
	MARSHAL_HF_BASE_WRITE_PROTECTED_HEADER = (1 << 4), /* the base data in the header is write protected and any change has to be an insert */
	MARSHAL_HF_BASE_WRITE_PROTECTED_DATA = (1 << 5), /* the base data in the data is write protected and any change has to be an insert */
	MARSHAL_HF_STACK_HEADER = (1 << 6), /* Is the header allocated on the stack and should NOT be freed? */
	MARSHAL_HF_INVALID_HEADER_SIGNATURE = (1 << 7) /* Is the signature INVALID (this flag is inverted so that it cen be set in the sam instruction as updating flags)*/
}MarshalHandleFlags;

typedef struct{
	MarshalHandleSection sections[MARSHAL_BT_COUNT];
	uint8 *memory_layout; // this handle can only be used to store the lay out of memory not to store real data.
	MarshalTypeID type_next[MARSHAL_BT_END_OF_HEADER + 1];
	MarshalAllocationID pointer_next; // ~0 if unknown
	uint32 flags;
	union{
		uint8 bytes[MARSHAL_HEADER_SIGNATURE_SIZE];
		uint64 blocks[MARSHAL_HEADER_SIGNATURE_SIZE / sizeof(uint64)];
	}header_signature;
#ifdef MARSHAL_VIRTUALIZATION_ENABLED
	void *virtualization_user;
	void *(*virtualization_func)(MarshalAllocationID allocation_id, size_t *content_size, MarshalTypeID *type, uint32 dimensions[MARSHAL_LIMIT_ALLOCATION_DIMENSIONS_FOLD_MAX], uint *dimension_fold_count, uint command, void *user);
#endif
	MarshalPoolHeader pool_memory; /* must always be last */
}MarshalHandleHeader;



extern int		marshal_verify(uint8 *data, size_t size, size_t starts[MARSHAL_BT_COUNT], MarshalTypeID max_handle_id[MARSHAL_BT_END_OF_HEADER + 1], uint32 *pointer_highest, MarshalVerificationLevel verify);

extern void		marshal_handle_compute_header_signature(MarshalHandleHeader *h);

extern uint8	*marshal_handle_add_to_end(MarshalHandleHeader *h, uint section_id, size_t size, size_t max_size);
extern boolean	marshal_handle_parse_erase(MarshalHandleHeader *h, uint section_id, uint32 content_id);
extern uint8	*marshal_handle_parse_find(MarshalHandleHeader *h, uint section_id, uint32 content_id);

extern uint8	*marshal_handle_parse_struct_find(MarshalHandleHeader *h, uint32 content_id);
extern uint8	*marshal_handle_parse_enum_find(MarshalHandleHeader *h, uint32 content_id);
extern uint8	*marshal_handle_parse_allocation_find(MarshalHandleHeader *h, uint32 content_id);
extern uint8	*marshal_handle_parse_allocation_find_typed(MarshalHandleHeader *h, uint32 content_id, MarshalTypeID type);
extern uint8	*marshal_handle_parse_union_find(MarshalHandleHeader *h, uint32 content_id);

extern uint8	*marshal_handle_memory_find(MarshalHandleHeader *h, uint section_id, size_t start, size_t *size);
extern size_t	marshal_handle_offset_find(MarshalHandleHeader *h, uint section_id, uint8 *position);

typedef enum{
	MARSHAL_P_NONE,
	MARSHAL_P_NONE_AND_STOP,
	MARSHAL_P_FOUND_AND_KEEP_GOING,
	MARSHAL_P_FOUND_AND_STOP
}MarshalParseFuncOutput;

void marshal_handle_parse_erase_all(MarshalHandleHeader *h, uint section_id, MarshalParseFuncOutput (*test)(uint8 *data, size_t *add, void *user), void *user);
void marshal_handle_parse_shrink_all(MarshalHandleHeader *h, uint section_id, MarshalParseFuncOutput (*test)(uint8 *data, size_t *add, size_t *new_size, void *user), void *user);
void marshal_handle_parse_grow_all(MarshalHandleHeader *h, uint section_id, 
								   MarshalParseFuncOutput (*test_func)(uint8 *data, size_t *add, size_t *new_size, void *user),
								   void (*write_func)(uint8 *old_data, uint8 *new_data, void *user), void *user);

/* Conversion */ 

typedef struct{
	size_t size;
	size_t padding;
}MarshalConvertParam;

extern void (*marshal_generated_lookup_table_vector[])(void *read, void *write, MarshalConvertParam *param);
extern void (*marshal_generated_lookup_table[])(void *read, void *write, MarshalConvertParam *param);

extern void		*marshal_convert_func_get(MarshalHandleHeader *from, MarshalHandleHeader *to, MarshalTypeID from_type,  uint from_vector, MarshalTypeID to_type, uint to_vector, MarshalConvertParam *param);
extern void		*marshal_convert_func_simple_get(MarshalHandleHeader *h, MarshalTypeID from_type,  uint from_vector, MarshalTypeID to_type, uint to_vector, MarshalConvertParam *param);


 /* OLD STUFF ---------------------------------- */ 


#ifdef DEPRICATED
extern uint8	marshal_control_type(uint8 *data);



extern uint32	marshal_validate_pointer_get(uint8 *data, size_t size);


extern size_t	marshal_member_data_size(uint8 *data);
extern size_t	marshal_block_size(uint8 *data);
extern uint32	marshal_member_storage_type(uint8 *data);
extern uint32	marshal_member_unit_type(uint8 *data);
extern char		*marshal_member_name_old(uint8 *data);
extern size_t	marshal_member_vector(uint8 *data);
extern size_t	marshal_member_sizeof(uint8 *data);
extern boolean	marshal_member_indirection(uint8 *data);
extern char		*marshal_member_comment(uint8 *data);
extern size_t	marshal_member_pack_old(uint8 *data, uint32 type, boolean indirection, uint32 vector, char *name, uint32 unit, char *comment);

extern size_t	marshal_struct_pack_old(uint8 *data, char *name);
extern char		*marshal_struct_name(uint8 *data);
extern size_t	MARSHAL_PACK_STRUCT_SIZE_GETof(uint8 *buffer, size_t size);

typedef enum{
	MARSHAL_EML_CONTROL = 0x0,
	MARSHAL_EML_ORDERD = 0x0,
	MARSHAL_EML_COUNT = 0x1,
	MARSHAL_EML_SIZE_HIGH = 0x2,
	MARSHAL_EML_SIZE_LOW = 0x3,
	MARSHAL_EML_NAME = 0x4
}MarshalEnumMemoryLayout;

#define MARSHAL_ENUM_MAX_NAME_SIZE 64

extern size_t	marshal_enum_pack_header(uint8 *buffer, char name[MARSHAL_ENUM_MAX_NAME_SIZE], uint8 count, boolean orderd, uint type);
extern size_t	marshal_enum_pack_enum_unorderd(uint8 *buffer, char name[MARSHAL_ENUM_MAX_NAME_SIZE], int64 value);
extern size_t	marshal_enum_pack_enum_orderd(uint8 *buffer, char name[MARSHAL_ENUM_MAX_NAME_SIZE]);
extern void		marshal_enum_pack_final_size(uint8 *buffer, size_t size);
extern char		*marshal_enum_unpack_header(uint8 *buffer, uint *type, uint *count, size_t *first_offset);
extern char		*marshal_enum_unpack_orderd(uint8 *buffer, size_t offset);
extern char		*marshal_enum_unpack_unorderd(uint8 *buffer, size_t offset, int64 *value);
extern size_t	marshal_enum_unpack_orderd_next(uint8 *buffer, size_t offset);
extern size_t	marshal_enum_unpack_unorderd_next(uint8 *buffer, size_t offset);
extern boolean	marshal_enum_unpack_find(uint8 *buffer, uint id, char name[MARSHAL_ENUM_MAX_NAME_SIZE], int64 *value);

extern void		marshal_print_struct(uint8 *buffer, size_t size);


extern MarshalTypeID marshal_allocation_type(uint8 *buffer);
extern size_t marshal_allocation_content_sizeof(uint8 *buffer);
extern uint8 *marshal_allocation_content(uint8 *buffer);
extern size_t marshal_allocation_size(uint8 *buffer, size_t content_size);
extern uint32 marshal_allocation_allocation_id(uint8 *buffer);
extern uint8 *marshal_allocation_write(uint8 *buffer, size_t content_size, uint type, uint32 allocation_id);


MarshalHandleHeader *marshal_handle_create_empty(size_t expected_size);
void marshal_handle_free(MarshalHandleHeader *h);
uint8 *marshal_handle_initialize(MarshalHandleHeader *h, size_t size);
uint8 *marshal_handle_find(MarshalMemoryInsertHead *insert, size_t start, size_t *size);
uint8 *marshal_handle_parse(MarshalHandleHeader *h, uint section, size_t *out_offset, size_t (*test_func)(uint8 *buffer, void *user), void *user);
void marshal_handle_insert(MarshalHandleHeader *h, uint section, size_t pos, size_t allocation, size_t (*write_func)(uint8 *buffer, void *user), void *user);
void marshal_handle_remove(MarshalHandleHeader *h, uint section, size_t pos, size_t size);
void marshal_handle_shrink(MarshalHandleHeader *h, uint section, size_t pos, size_t old_size, size_t new_size, size_t allocation_size/*, void (*compact_func)(uint8 *old_mem, uint8 *new_mem, void *user), void *user*/);
void marshal_buffer_print(MarshalHandleHeader *h);


typedef enum{
	MARSHAL_PFC_KEEP_GOING = 0,
	MARSHAL_PFC_FREE = 1,
	MARSHAL_PFC_INSERT_BEFORE = 2,
	MARSHAL_PFC_INSERT_AFTER = 3,
	MARSHAL_PFC_EXTEND = 4,
	MARSHAL_PFC_SHRINK = 5, 
	MARSHAL_PFC_DONE = 8,
	MARSHAL_PFC_FREE_AND_STOP = 9,
	MARSHAL_PFC_INSERT_BEFORE_AND_STOP = 10,
	MARSHAL_PFC_INSERT_AFTER_AND_STOP = 11,
	MARSHAL_PFC_EXTEND_AND_STOP = 12,
	MARSHAL_PFC_SHRINK_AND_STOP = 13
}MarshalParseFuncCommand;

uint8 *marshal_handle_parse2(MarshalHandleHeader *h, uint section, size_t parse_start, 
							 MarshalParseFuncCommand (*test_func)(uint8 *buffer, size_t *size, size_t *new_size, void *user), 
							 size_t (*write_func)(uint8 *buffer, void *user), void *user);

typedef struct{
	MarshalParseFuncCommand (*test_func[9])(uint8 *buffer, void *params, size_t size, size_t *new_size, void *user);
	size_t (*write_func)(uint8 *write_buffer, uint8 *previous_buffer, void *user);
}MarshaParseParams;

uint8 *marshal_handle_parse3(MarshalHandleHeader *h, uint section, size_t parse_start, MarshaParseParams *params, void *user);

uint marshal_member_get(MarshalHandleHeader *h, char *member_name, char *struct_name, uint32 type, uint32 vector, uint16 target, uint32 unit, char *comment);
uint marshal_member_set(MarshalHandleHeader *h, char *member_name, char *struct_name, uint32 type, uint32 vector, uint16 target, uint32 unit, char *comment);
uint marshal_member_create(MarshalHandleHeader *h, char *member_name, char *struct_name, uint32 type, uint32 vector, uint16 target, uint32 unit, char *comment);


#endif
 /* END OF OLD STUFF ---------------------------------- */ 

/* marshal_struct_pack.c */

typedef struct{
	uint32 type_offset;
	uint32 counter_offset;
	uint32 size_of;
	uint8 type_type;
	uint8 counter_type;
	uint8 alignmnet;
}MarshalMemoryLayout;

typedef enum{
	MARSHAL_MPEB_TYPE_EXPANDED = 0x0, // 1 bit - do we store a default value
	MARSHAL_MPEB_UNIT_SIZE = 0x1, // 2 bits - do we need 0, 1, 2 or 4 bits for unit.
	MARSHAL_MPEB_COMMENT_ENABLE = 0x3, // 1 bit - Do we have a comment?
	MARSHAL_MPEB_RANGE_ENABLE = 0x4, // 2 bits - used to extend size of member
	MARSHAL_MPEB_DEFAULT_ENABLE = 0x5, // 1 bit - do we store a default value
	MARSHAL_MPEB_EXTENDED_MEMBER_SIZE = 0x6, // 2 bits - used to extend size of member
}MarshalMemberEnableBits;

typedef enum{
	MARSHAL_MPLO_HEADER,
	MARSHAL_MPLO_MEMBER_SIZE,
	MARSHAL_MPLO_VECTOR,
	MARSHAL_MPLO_TYPE,
	MARSHAL_MPLO_NAME,
	MARSHAL_MPLO_UNIT,
	MARSHAL_MPLO_COMMENT,
	MARSHAL_MPLO_RANGE,
	MARSHAL_MPLO_DEFAULT
}MarshalMemberPackLayoutOrder;

#define MARSHAL_MPLO_DYNMIC_START 5
/*
#define MARSHAL_TYPE_ID(d) (MARSHAL_TYPE_CUSTOM_ID_START + ((((MarshalTypeID)d[1]) << 2) + (d[0] & 7))
#define MARSHAL_TYPE_ID_MINUS_CUSTOM_ID_START(d) ((((MarshalTypeID)d[1]) << 2) + (d[0] & 7))
*/

#define MARSHAL_PACK_STRUCT_SIZE_GET(d) ((size_t)(d)[4] | (((size_t)(d)[5]) << 8) | (((size_t)(d)[6]) << 16))
#define MARSHAL_PACK_STRUCT_TYPE_ID_GET(d) (((MarshalTypeID)(d)[1] | ((MarshalTypeID)(d)[2] << 8)))
#define MARSHAL_STRUCT_HEADER_SIZE(d) ((d)[7] + MARSHAL_STRUCT_MIN_SIZE)
#define MARSHAL_STRUCT_NAME_OFFSET 8


#define MARSHAL_STRUCT_MIN_SIZE (MARSHAL_STRUCT_NAME_OFFSET + 1) /* header plus two terminatuions for name and comment */
#define MARSHAL_STRUCT_MAX_SIZE (MARSHAL_STRUCT_MIN_SIZE + 255)

#define MARSHAL_PACK_STRING_NAME_OPTIMIZATION



#define MARSHAL_STRUCT_MEMBER_NAME(d) (&(d)[MARSHAL_MPLO_NAME + (((d)[MARSHAL_MPLO_HEADER] >> MARSHAL_MPEB_TYPE_EXPANDED) & 1)])

//#define MARSHAL_STRUCT_MEMBER_TYPE(d) ((((uint32)(d)[MARSHAL_MPLO_TYPE_LOW] >> 6) & 3) | (((uint32)(d)[MARSHAL_MPLO_TYPE_HIGH] << 2)))
//#define MARSHAL_STRUCT_MEMBER_TYPE_WRITE(d, t) do{(d)[MARSHAL_MPLO_TYPE_LOW] = ((d)[MARSHAL_MPLO_TYPE_LOW] & ~(3 << 6)) | ((((t)) & 3) << 6); (d)[MARSHAL_MPLO_TYPE_HIGH] = (t) >> 2;}while(FALSE)
#define MARSHAL_STRUCT_MEMBER_SIZE(d)  ((size_t)(d)[MARSHAL_MPLO_MEMBER_SIZE] | (((size_t)(d)[MARSHAL_MPLO_MEMBER_SIZE] << (8 - MARSHAL_MPEB_EXTENDED_MEMBER_SIZE)) & (3 << 8)))
#define MARSHAL_STRUCT_MEMBER_SIZE_OF(d)  ((size_t)((d)[MARSHAL_MPLO_VECTOR]) + 1)
#define MARSHAL_STRUCT_MEMBER_MIN_SIZE (3 + 4)


extern size_t marshal_struct_pack_sizeof(char *name, char *comment);
extern size_t marshal_struct_header_unpack_size_of(uint8 *data);
extern size_t marshal_struct_unpack(uint8 *data, MarshalTypeID *type_id, char **name, char **comment);
extern size_t marshal_struct_pack(uint8 *data, MarshalTypeID type_id, char *name, char *comment, uint8 unit);
extern size_t marshal_struct_validate(uint8 *data, size_t size, boolean silent);
extern size_t marshal_struct_unpack_sizeof(uint8 *data);
extern boolean marshal_struct_unpack_default_value(uint8 *data, uint8 *memory_buffer, size_t *size_of_out);
extern void marshal_struct_pack_size(uint8 *data, size_t size);
extern size_t marshal_member_pack(uint8 *data, uint32 type, uint32 vector, char *name, uint32 unit, MarshalStructMemberRange *range, void *default_value, char *comment);
extern size_t marshal_member_pack_sizeof(uint32 type, uint32 vector, char *name, uint32 unit, MarshalStructMemberRange *range, void *default_value,  char *comment);
extern size_t marshal_member_pack_new(uint8 *data, MarshalStructMember *member);
extern size_t marshal_member_pack_sizeof_new(MarshalStructMember *member);
extern size_t marshal_member_unpack(uint8 *data, uint32 *type, uint32 *vector, char **name, uint32 *unit, MarshalStructMemberRange *range, void *default_value, char **comment);
extern size_t marshal_member_unpack_new(uint8 *data, MarshalStructMember *member);
extern size_t marshal_member_unpack_limited(uint8 *data, uint32 *type, size_t *size_of);
extern uint8 *marshal_member_unpack_layout(uint8 *data);
extern uint32 marshal_struct_compatibility_score(uint8 *data_from, uint8 *data_to);

extern size_t marshal_member_skip_to_end(uint8 *data, size_t size);
//extern size_t marshal_member_name(uint8 *data, char **name, size_t *size_of);
extern size_t marshal_member_validate(uint8 *data, size_t size, boolean silent);

/* unions*/

typedef enum{
	MARSHAL_PUO_HEADER = 0,
	MARSHAL_PUO_TYPE_LOW = 1,
	MARSHAL_PUO_TYPE_HIGH = 2,
	MARSHAL_PUO_SIZE_LOW = 3,
	MARSHAL_PUO_SIZE_HIGH = 4,
	MARSHAL_PUO_TYPE_COUNT_SMALL = 5,
	MARSHAL_PUO_MEMBER_LIST_8BIT = 6,
	//		list of small members
	MARSHAL_PUO_TYPE_COUNT_LARGE_LOW = 0,
	MARSHAL_PUO_TYPE_COUNT_LARGE_HIGH = 1,
	MARSHAL_PUO_MEMBER_LIST_16BIT = 2,
	//		list of large
	MARSHAL_PUO_NAME = 0,
}MarshalPackUnionOffsets;



#define MARSHAL_PACK_UNION_TYPE_ID_GET(d) ((MarshalTypeID)(d)[MARSHAL_PUO_TYPE_LOW] | ((MarshalTypeID)(d)[MARSHAL_PUO_TYPE_HIGH] << 8))
#define MARSHAL_PACK_UNION_SIZE_GET(d) ((size_t)(d)[MARSHAL_PUO_SIZE_LOW] | ((size_t)(d)[MARSHAL_PUO_TYPE_HIGH] << 8))

extern size_t marshal_pack_union_pack(uint8 *data, MarshalTypeID id, char *union_name, uint member_count, MarshalTypeID *type_array);
extern size_t marshal_pack_union_pack_sizeof(char *union_name, uint member_count, MarshalTypeID *type_array);
extern size_t marshal_pack_union_unpack(uint8 *data, char **name, uint *member_count);
extern char	*marshal_pack_union_unpack_name(uint8 *data);
extern MarshalTypeID marshal_pack_union_unpack_first_member(uint8 *data);
extern boolean marshal_pack_union_member_test(uint8 *data, MarshalTypeID type);
extern boolean marshal_union_match_test(MarshalHandleHeader *h, MarshalTypeID id, MarshalTypeID type);
extern size_t marshal_union_validate(uint8 *data, size_t size, boolean silent);

/* enums */

#define MARSHAL_PACK_ENUM_SIZE_GET(d) (((size_t)((d)[3]) | ((size_t)((d)[4]) << 8)) + (((d)[MARSHAL_ENUM_COUNT_OFFSET] >> 2) & ~1))
// #define MARSHAL_PACK_ENUM_ORDERD_TYPE_ID_GET(d) (((MarshalTypeID)((d)[1]) << 2) + MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD)
// #define MARSHAL_PACK_ENUM_UNORDERD_TYPE_ID_GET(d) (((MarshalTypeID)((d)[1]) << 2) + MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD)

#define MARSHAL_PACK_ENUM_TYPE_ID_GET(d) (((MarshalTypeID)((d)[2]) << 8) | (MarshalTypeID)(d)[1])
#define MARSHAL_ENUM_ORDERD_NAME_OFFSET 6
#define MARSHAL_ENUM_COUNT_OFFSET 5
#define MARSHAL_PACK_ENUM_ORDERD_NAME_GET(d) (&(d)[MARSHAL_ENUM_ORDERD_NAME_OFFSET])

#define MARSHAL_PACK_ENUM_COUNT_GET(d) (((uint)d[MARSHAL_ENUM_COUNT_OFFSET]) + 1)

#define MARSHAL_PACK_ENUM_UNORDERD_VALUE_TYPE_GET(d) (*(d) >> 3)

#define MARSHAL_PACK_ENUM_UNORDERD_NAME_GET(d) &d[(((d)[MARSHAL_ENUM_COUNT_OFFSET] + 1) << marshal_type_shift[((d)[0] >> 3)]) + MARSHAL_ENUM_ORDERD_NAME_OFFSET]

#define MARSHAL_PACK_ENUM_UNORDERD_NAME_VALUE_ARRAY(d) (&d[MARSHAL_ENUM_ORDERD_NAME_OFFSET])

/*
extern size_t marshal_pack_enum_orderd_pack(uint8 *data, MarshalTypeID type, char *name, uint member_count, char **names, boolean null_terminated);
extern size_t marshal_pack_enum_orderd_pack_sizeof(char *name, uint member_count, char **names, boolean null_terminated);
extern size_t marshal_pack_enum_orderd_unpack(uint8 *data, char **name, uint *member_count, char *names[256]);
extern char *marshal_pack_enum_enum_get(uint8 *data, uint8 id);
extern size_t marshal_pack_enum_orderd_validate(uint8 *data, size_t size, boolean silent);
extern uint marshal_pack_enum_enum_slot_lookup(uint8 *data, char *enum_name);
*/
extern MarshalType marshal_pack_enum_order_type(int64 *values, uint count);
extern size_t marshal_pack_enum_pack(uint8 *data, MarshalTypeID type, char *name, uint member_count, MarshalTypeID value_type, void *values, char **names, boolean null_terminated);
extern size_t marshal_pack_enum_pack_sizeof(char *name, uint member_count, MarshalTypeID value_type, char **names, boolean null_terminated);
extern size_t marshal_pack_enum_unpack(uint8 *data, char **name, uint *member_count, MarshalTypeID *value_type, MarshalEnumValueBuffer *values, char *names[256]);
extern char *marshal_pack_enum_enum_get(uint8 *data, uint8 id);
extern int64 marshal_pack_enum_enum_value_lookup(uint8 *data, char *enum_name);
extern uint marshal_pack_enum_enum_slot_lookup(uint8 *data, char *name);
extern uint marshal_pack_enum_value_typed_to_slot_get(uint8 *data, void *value, MarshalTypeID type);
extern void marshal_pack_enum_slot_to_value_typed_get(uint8 *data, uint slot, void *output, MarshalTypeID type);
extern char *marshal_pack_enum_value_name_get(uint8 *data, int64 value);
extern uint marshal_pack_enum_value_slot_get(uint8 *data, uint8 *value);
extern void marshal_pack_enum_id_value_array_lookup(uint8 *data, uint8 *ids, uint array_length, uint8 *write_buffer, MarshalTypeID write_type);
extern void marshal_pack_enum_value_array_lookup(uint8 *data, uint8 *ids, MarshalTypeID id_type, uint array_length, uint8 *write_buffer, MarshalTypeID write_type);
// extern uint marshal_pack_enum_value_array_get(uint8 *data, int64 array[256]);
extern uint marshal_pack_enum_enum_conversion(uint8 * output, uint8 * data_from, uint8 * data_to);
extern size_t marshal_pack_enum_validate(uint8 *data, size_t size, boolean silent);


typedef enum{
	MARSHAL_PAO_HEADER = 0,
	MARSHAL_PAO_TYPE_LOW = 1,
	MARSHAL_PAO_TYPE_HIGH = 2,
	MARSHAL_PAO_SIZE_START = 3,
	MARSHAL_PAO_ALLOCATION_ID_START = 8,
	MARSHAL_PAO_DIM_START = 12,
}MarshalPackAllocationOffsets;

#define MARSHAL_PACK_ALLOCATION_HEADER_SIZE(d) (MARSHAL_PAO_DIM_START + ((((d)[MARSHAL_PAO_HEADER] >> 5) & 7) << 2))
#define MARSHAL_PACK_ALLOCATION_UNPACK_SIZE_GET(d) (MARSHAL_PACK_ALLOCATION_HEADER_SIZE(d) + ((size_t)((d)[MARSHAL_PAO_SIZE_START]) | ((size_t)((d)[MARSHAL_PAO_SIZE_START + 1]) << 8) | ((size_t)((d)[MARSHAL_PAO_SIZE_START + 2]) << 16) | ((size_t)((d)[MARSHAL_PAO_SIZE_START + 3]) << 24) | ((size_t)((d)[MARSHAL_PAO_SIZE_START + 4]) << 32)))
#define MARSHAL_PACK_ALLOCATION_PACK_SIZE_GET(content_size, folds_count) (MARSHAL_PAO_DIM_START + (content_size) + ((folds_count) << 2))
#define MARSHAL_PACK_ALLOCATION_ID_GET(d) ((MarshalAllocationID)((d)[MARSHAL_PAO_ALLOCATION_ID_START]) | ((MarshalAllocationID)((d)[MARSHAL_PAO_ALLOCATION_ID_START + 1]) << 8) | ((MarshalAllocationID)((d)[MARSHAL_PAO_ALLOCATION_ID_START + 2]) << 16) | ((MarshalAllocationID)((d)[MARSHAL_PAO_ALLOCATION_ID_START + 3]) << 24))
#define MARSHAL_PACK_ALLOCATION_TYPE_GET(d) ((MarshalTypeID)((d)[MARSHAL_PAO_TYPE_LOW]) | ((MarshalTypeID)((d)[MARSHAL_PAO_TYPE_HIGH]) << 8))
#define MARSHAL_PACK_ALLOCATION_FOLDS_GET(d) (((d)[MARSHAL_PAO_HEADER] >> 5) & 7)
#define MARSHAL_PACK_ALLOCATION_CONTENT_SIZE_GET(d) (((size_t)((d)[MARSHAL_PAO_SIZE_START]) | ((size_t)((d)[MARSHAL_PAO_SIZE_START + 1]) << 8) | ((size_t)((d)[MARSHAL_PAO_SIZE_START + 2]) << 16) | ((size_t)((d)[MARSHAL_PAO_SIZE_START + 3]) << 24) | ((size_t)((d)[MARSHAL_PAO_SIZE_START + 4]) << 32)))

extern uint8 *marshal_pack_allocation_pack(uint8 *buffer, size_t content_size, MarshalTypeID type, MarshalAllocationID allocation_id, uint32 *dimensions, uint dimensions_count);
extern void	marshal_pack_allocation_pack_size_only(uint8 *buffer, size_t content_size);
extern uint8 *marshal_pack_allocation_unpack(uint8 *buffer, size_t *content_size, MarshalTypeID *type, MarshalAllocationID *allocation_id, uint32 dimensions[MARSHAL_LIMIT_ALLOCATION_DIMENSIONS_FOLD_MAX], uint *dimensions_count);
extern size_t marshal_pack_allocation_validate(uint8 *buffer, size_t size, boolean silent);

/* finternal struct lookup function */

boolean marshal_struct_member_lookup_by_name_internal(MarshalHandleHeader *h, MarshalTypeID struct_id, 
																					char *name,
																					MarshalTypeID *type,
																					size_t *size_of_member,
																					size_t *offset,
																					size_t *struct_size);


/* functions that clean up references to dead data */

extern void marshal_union_delete_reference_to_type(MarshalHandleHeader *h, MarshalTypeID id);
extern void marshal_struct_replace_reference_to_type(MarshalHandleHeader *h, MarshalTypeID id, MarshalTypeID replacement);
extern void marshal_allocation_delete_reference_to_type(MarshalHandleHeader *h, MarshalTypeID id);

/* convert numbers to text */

extern void marshal_convert_text_from_number(char string_buffer[64], MarshalTypeID number_type, uint8 *data);
extern size_t marshal_convert_text(char *text_buffer, size_t buffer_size, MarshalHandleHeader *h, uint8 *data, uint array, MarshalTypeID type);
extern size_t marshal_convert_text_length(MarshalHandleHeader *h, uint8 *data, uint array, MarshalTypeID type);

/* convert enums */

void marshal_convert_enum_marshal_marshal_enum_to_enum(MarshalHandleHeader *from, MarshalHandleHeader *to, uint8 *read, uint8 *write, uint array, MarshalTypeID from_type, MarshalTypeID to_type);
void marshal_convert_enum_marshal_memory_enum_to_enum(MarshalHandleHeader *from, MarshalHandleHeader *to, uint8 *read, int *write, uint array, MarshalTypeID from_type, MarshalTypeID to_type);
void marshal_convert_enum_memory_marshal_enum_to_enum(MarshalHandleHeader *from, MarshalHandleHeader *to, int *read, uint8 *write, uint array, MarshalTypeID from_type, MarshalTypeID to_type);
void marshal_convert_enum_memory_memory_enum_to_enum(MarshalHandleHeader *from, MarshalHandleHeader *to, int *read, int *write, uint array, MarshalTypeID from_type, MarshalTypeID to_type);

void marshal_convert_enum_enum_to_value(MarshalHandleHeader *from, MarshalHandleHeader *to, uint8 *read, uint8 *write, uint array, MarshalTypeID from_type, MarshalTypeID to_type, boolean from_memory);
void marshal_convert_enum_value_to_enum(MarshalHandleHeader *from, MarshalHandleHeader *to, uint8 *read, uint8 *write, uint array, MarshalTypeID from_type, MarshalTypeID to_type);

/* Transform */

#define MARSHAL_TANSFORM_COMPILE_DEBUG_PRINT		
#define MARSHAL_TANSFORM_EXECUTION_DEBUG_PRINT
#define MARSHAL_TANSFORM_OFFSET_DEBUG_PRINT

typedef enum{
	MARSHAL_TIS_END, /* end operation */
	MARSHAL_TIS_SKIP, /* skip writing */
	MARSHAL_TIS_MEMSET, /* Set memory to ZERO */
	MARSHAL_TIS_MEMCPY_FROM_SOURCE,
	MARSHAL_TIS_MEMCPY_FROM_DEFAULT,
	MARSHAL_TIS_MEMCPY_FROM_INSTRUCTIONS,
	MARSHAL_TIS_TYPE_CONVERT,
	MARSHAL_TIS_TYPE_CONVERT_VECTOR,
	MARSHAL_TIS_DYNAMIC,
	MARSHAL_TIS_DYNAMIC_STRUCT,
	MARSHAL_TIS_TYPE_TO_TEXT_BUFFER,
	MARSHAL_TIS_TYPE_TO_TEXT_POINTER,
	MARSHAL_TIS_VALUE_TO_ENUM,
	MARSHAL_TIS_ENUM_TO_VALUE,
	MARSHAL_TIS_ENUM_TO_ENUM,
	MARSHAL_TIS_COUNT
}MarshalTransformInstructionSet;

typedef enum{
	MARSHAL_TIB_UNKNON_TYPE_FROM = 1,
	MARSHAL_TIB_UNKNON_TYPE_TO = 2,
	MARSHAL_TIB_INDIRECTION_FROM = 4,
	MARSHAL_TIB_INDIRECTION_TO = 8,
}MarshalTransformInstructionBits;

typedef enum{
	MARSHAL_TID_NEW_INSTRUCTION = 255,
	MARSHAL_TID_TYPE_FROM = 252,
	MARSHAL_TID_TYPE_TO = 251,
	MARSHAL_TID_LAYOUT_FROM = 250,
	MARSHAL_TID_LAYOUT_TO = 249
}MarshalTransformInstructionDebug;

#define MARSHAL_INSERT_DEBUG_INSTRUCTIONS 


extern char *marshal_transform_instruction_names[MARSHAL_TIS_COUNT];

typedef struct{
	uint32 offset;
	uint16 from_type;
	uint16 to_type;
}MarshalTransformWorkOrder;

extern boolean marshal_transform_work_order_struct(MarshalHandleHeader *from, MarshalHandleHeader *to, MarshalTypeID from_type, MarshalTypeID to_type, MarshalTransformWorkOrder table[256], uint *table_used);
extern void marshal_transform_work_order(MarshalHandleHeader *from, MarshalHandleHeader *to, MarshalTransformWorkOrder table[256], uint *table_used, MarshalTypeID from_type, MarshalTypeID to_type);
extern void marshal_transform_work_order_pack(MarshalTransformWorkOrder *table, uint8 *buffer, uint instructuion_length);
extern uint marshal_transform_work_order_find(MarshalTypeID from_type, MarshalTypeID to_type, uint8 *instructuions, uint instructuion_length);

#define MARSHAL_TRANSFORM_WORK_ORDER_HEADER_SIZE 4
 
typedef struct{
	boolean has_indirection;
	MarshalTypeID expected_type;
	uint32 vector;
	uint32 travel;
	MarshalMemoryLayout layout;
}MarshalTransformIndirectionData;

extern MarshalTransformInstructionSet marshal_transform_transfer_instruction(MarshalTypeID type_from, MarshalTypeID type_to, uint vector, uint8 *output_params, uint *output_param_length);
extern size_t marshal_transform_execute_header_pack(uint8 *buffer, uint8 command, uint8 bits, size_t travel, size_t source_offset, size_t array_length, char *name);

extern boolean marshal_transform_type_match(uint8 **instructions,
											MarshalHandleHeader *from, 
											MarshalHandleHeader *to, 
											MarshalTypeID container_type, 
											MarshalTypeID *from_type, 
											MarshalTypeID *to_type, 
											uint32 *from_indirection, 
											uint32 *to_indirection, 
											uint8 *comment_to);

boolean marshal_transform_type_match_union_type_lookup(MarshalHandleHeader *union_handle, int32 select, MarshalTypeID *type_in_out, uint *indirection_out, uint32 *vector_out);

boolean marshal_transform_type_match_union(MarshalHandleHeader *union_handle, MarshalTypeID *union_type, MarshalHandleHeader *matching_handle, MarshalTypeID matching_type, uint32 *indirection, int32 *select, boolean match_to);


void marshal_handle_debug_test(MarshalHandleHeader *h);


/* Parser */

#define MARSHAL_PARSE_DEFINE MARSHAL_BT_COUNT

typedef struct{
	char  *name;
	size_t name_length;
	struct{
		struct{
			size_t size_and_offset;
			MarshalTypeID type_id;
			uint32 size;
			uint32 identifyer_offset;
			uint32 identifyer_type;
			uint8 alignment;
		}member;
		struct{
			int64 integer;
			double real;
		}value;
	}shared;
	MarshalBlockType block_type;
}MarshalParserType;




typedef struct{
	uint8 *layout_buffer;
	uint8 *pack_buffer;
	size_t allocation_size;
	size_t layout_buffer_size;
	size_t layout_buffer_used;
	size_t pack_buffer_used;
	size_t types_used[MARSHAL_BT_COUNT];
	uint32 ids[MARSHAL_BT_COUNT];
	MarshalParserType *types;
	uint type_count;
}MarshalParseBuffers;

typedef enum{
	MARSHAL_PMI_INCLUDE,
	MARSHAL_PMI_IGNORE,
	MARSHAL_PMI_PROTECT,
	MARSHAL_PMI_SET
}MarshalParserMemberInclusion;

typedef struct{
	MarshalTypeID type;
	uint32 unit;
	char *indirection_expressions;
	struct{
		char *expression;
		uint64 value;
	}vector;
	char *name;
	char *comment;
	void *default_value;
	char *id;
	size_t size_of;
	union{
		int64 struct_offset;
		int64 union_identifyer;
	}param;
	uint8 alignment;
	boolean completed;
	MarshalParserMemberInclusion included;
	uint member_count;
}MarshalParserMember;

extern const uint64 marshal_parser_name_lookup[4];

#define MARSHAL_SKIP_WHITE_SPACE(text) for(;*text <= ' ' && *text != 0; text++);
#define MARSHAL_SKIP_NAME(text) for(;marshal_parser_name_lookup[(uint64)*text >> 6] & ((uint64)1 << ((uint64)*text & (uint64)63)); text++);
#define MARSHAL_SKIP_NUMBER(text) for(;(*text >= '0' && *text <= '9') || *text == '.'; text++);
#define MARSHAL_COPY_NAME(buffer, text, buffer_size) for(i = 0; i < buffer_size - 1 && ((*text >= 'A' && *text <= 'Z') || (*text >= 'a' && *text <= 'z') || (*text >= '0' && *text <= '9') || *text == '_'); text++) buffer[i++] = *text; buffer[i] = '\0';

#define MARSHAL_PARSER_LAYOUT_COMPUTE_SIZE_MAX (1 + sizeof(uint32) + sizeof(int64) * 2)

extern uint marshal_parser_copy_name(char name_buffer[MARSHAL_LIMIT_NAME_SIZE_MAX], char *name);

/* marshal_parser_layout_create.c */

#define MARSHAL_PARSER_LAYOUT_SIZE_COMPUTE 6

typedef enum{
	MARSHAL_PCT_DISABLED,
	MARSHAL_PCT_FIXED_INTEGER,
	MARSHAL_PCT_MEMBER_DEPENDENT,
	MARSHAL_PCT_INTEGER_COMPUTE,
	MARSHAL_PCT_DOUBLE_COMPUTE
}MarshalParserComputeType;

typedef struct{
	MarshalParserComputeType type;
	MarshalTypeID read_type;
	int32 read_offset;
	union{
		double real[2];
		uint64 integer[2];
	}values;
	boolean mult;
	boolean divide;
	boolean add;
	boolean subtract;
}MarshalParserLayoutCompute;

typedef struct{
	size_t alignment;
	size_t structure_size;
	MarshalParserLayoutCompute size;
	uint8 memset_instruction[sizeof(32) + 1 + sizeof(uint64)];
	MarshalParserLayoutCompute identifyer_inside;
	uint8 *init_instructions;
	MarshalTypeID type;
}MarshalParserLayoutStructHeader;

typedef struct{
	MarshalParserLayoutCompute expression;
	MarshalParserLayoutCompute vector;
	MarshalParserLayoutCompute identifyer_outside;
	MarshalTypeID type;
	int64 member_identifier_id; // unions store identifiers
	int64 offset; // struct store offset
	uint indirection_count;
	uint dimentions;
	MarshalParserLayoutCompute indirection_expression[8];
}MarshalParserLayoutStructMember;


extern uint marshal_parser_layout_pack_compute(uint8 *buffer, int32 offset, uint32 read_type, boolean add, boolean multiply, boolean floating_point, boolean x, void *values);
extern uint marshal_parser_layout_create(uint8 *layout_instructions, MarshalParserMember *member, uint member_count, uint member_select, MarshalParserType *types, uint type_count);

extern boolean marshal_parser_layout_find_offset(MarshalParserMember *members, uint start, char *name, MarshalParserType *types, uint type_count, int *output_offset, MarshalTypeID *output_type);

extern uint8 *marshal_parser_layout_type_find(uint8 *buffer, MarshalTypeID type);
extern uint8 *marshal_parser_layout_header_unpack(uint8 *layout_instructions, MarshalParserLayoutStructHeader *output);
extern uint8 *marshal_parser_layout_member_unpack(uint8 *layout_instructions, MarshalParserLayoutStructMember *output, uint skip);

/* marshal_parser_expression.c */

extern boolean marshal_expression_parser_const(char *expression, MarshalParserType *types, uint type_count, int64 *output_value_integer, double *output_value_double, boolean integer_only);
extern boolean marshal_expression_parser_default(uint8 buffer[MARSHAL_PARSER_LAYOUT_SIZE_COMPUTE], MarshalTypeID type, uint array, char *string, MarshalParserType *types, uint type_count);

typedef enum{
	MARSHAL_EPT_SIZE, /* must be reversable integer */
	MARSHAL_EPT_VALUE_INTEGER, 
	MARSHAL_EPT_VALUE_FLOATING_POINT
}MarshalExpressionParserType;

extern uint marshal_expression_parser_dynamic_size(char *expression, uint8 buffer[MARSHAL_PARSER_LAYOUT_SIZE_COMPUTE], MarshalParserMember *members, uint current_member, MarshalParserType *types, uint type_count, uint64 *mult_add);
extern uint marshal_expression_parser_dynamic_integer(char *expression, uint8 buffer[MARSHAL_PARSER_LAYOUT_SIZE_COMPUTE], MarshalParserType *types, uint type_count);
extern uint marshal_expression_parser_dynamic_floating_point(char *expression, uint8 buffer[MARSHAL_PARSER_LAYOUT_SIZE_COMPUTE], MarshalParserType *types, uint type_count);

/* marshal_parser_create_marshal.c */

extern size_t marshal_parser_default(MarshalParserMember *member, MarshalParserType *types, uint *type_count, uint8 *default_buffer);

extern void marshal_parser_create_marshal_struct(MarshalParserMember *member, MarshalParseBuffers *buffers);
extern boolean marshal_parser_create_marshal_union(MarshalParserMember *member, MarshalParseBuffers *buffers);
extern uint marshal_parser_create_marshal_enum(char *name, uint enum_count, char *enum_names[256], MarshalEnumValueBuffer *enum_values, MarshalTypeID value_type, MarshalParseBuffers *buffers);


