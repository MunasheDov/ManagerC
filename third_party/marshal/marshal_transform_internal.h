

// options: In offset, 0, 8, 16, 32 - 2 bit
//			out offset, 0, 8, 16, 32 - 2 bit 

// #define MARSHAL_PRINT_COMPILATION_DEBUG
// #define MARSHAL_PRINT_EXECUTION_DEBUG


#define MARSHAL_TRANSFORM_HEADER (MARSHAL_HEADER_SIGNATURE_SIZE * 2 + 1)

extern boolean marshal_transform_internal(void *cache, MarshalHandleHeader *from, MarshalHandleHeader *to, uint8 *from_buffer, uint8 *to_buffer);


extern uint marshal_transform_union_count(MarshalHandleHeader *from,
											MarshalParserLayoutStructMember *member_from,
											MarshalHandleHeader *to,
											MarshalParserLayoutStructMember *member_to,
											boolean from_is_layout,
											boolean to_is_layout,
											uint8 *instructions,
											size_t *count);

extern uint  marshal_transform_union_select(MarshalHandleHeader *from,
											MarshalParserLayoutStructMember *member_from,
											MarshalHandleHeader *to,
											MarshalParserLayoutStructMember *member_to,
											size_t loop,
											MarshalParserLayoutStructMember **member_from_pointer,
											MarshalParserLayoutStructMember **member_to_pointer,
											boolean from_is_layout,
											boolean to_is_layout,
											MarshalParserLayoutStructMember *member_buffer,
											uint8 *instruction,
											uint8 *instruction_union_start);

size_t marshal_transform_compiler_memory_size(uint8 *layout_instructions);

typedef struct{
	uint8 *pointer_from;
	uint8 *pointer_to;
	uint32 allocation_id;
	uint32 identifyer; // stores either the instruction offset, if highest bit is set, or two 16 bit types.
	size_t array;
}MarshalTransformAllocation;

extern boolean marshal_transform_allocate_defer(MarshalHandleHeader *handle, uint8 *input_pointer, MarshalAllocationID input_id, uint8**output_pointer, MarshalAllocationID *allocation_id, MarshalTypeID type, uint32 identifyer, size_t elements, size_t size_of, MarshalTransformAllocation **allocation_list, uint *allocation_list_length);

typedef enum{
	MARSHAL_TIEP_FIRST_MULT,
	MARSHAL_TIEP_FIRST_DIV,
	MARSHAL_TIEP_ADD,
	MARSHAL_TIEP_SUBTRACT,
	MARSHAL_TIEP_SECOND_MULT,
	MARSHAL_TIEP_SECOND_DIV,
	MARSHAL_TIEP_COUNT
}MarshalTransformIntegerExpressionParams;

typedef enum{
	MARSHAL_OP_END,
	MARSHAL_OP_START,
	MARSHAL_OP_FROM_OFFSET32,
	MARSHAL_OP_TO_OFFSET32,
	MARSHAL_OP_FROM_INDIRECT_POINTER,
	MARSHAL_OP_FROM_INDIRECT_MARSHAL_NUMBERS,
	MARSHAL_OP_FROM_INDIRECT_MARSHAL_TYPED,
	MARSHAL_OP_ALLOCATE_MEMORY, // allocate 
	MARSHAL_OP_ALLOCATE_MEMORY_DEFER,
	MARSHAL_OP_ALLOCATE_MEMORY_STRUCT_DEFER,
	MARSHAL_OP_ALLOCATE_MARSHAL,
	MARSHAL_OP_ALLOCATE_MARSHAL_DEFER,
	MARSHAL_OP_ALLOCATE_MARSHAL_STRUCT_DEFER,
	MARSHAL_OP_SIZE_SET,
	MARSHAL_OP_SIZE_CLAMP,
	MARSHAL_OP_SIZE_STRING,
	MARSHAL_OP_SIZE_STRING_CONVERT,
	MARSHAL_OP_ALLOC_SET,
	MARSHAL_OP_DIMENSION_SET,
	MARSHAL_OP_SIZE_LOOKUP,
	MARSHAL_OP_SIZE_LOOKUP_ADD,
	MARSHAL_OP_SIZE_LOOKUP_SUBTRACT,
	MARSHAL_OP_SIZE_LOOKUP_MULT,
	MARSHAL_OP_SIZE_LOOKUP_MULT_ADD,
	MARSHAL_OP_SIZE_LOOKUP_MULT_SUBTRACT,
	MARSHAL_OP_SIZE_LOOKUP_DIVIDE,
	MARSHAL_OP_SIZE_LOOKUP_DIVIDE_ADD,
	MARSHAL_OP_SIZE_LOOKUP_DIVIDE_SUBTRACT,
	MARSHAL_OP_SIZE_WRITE,
	MARSHAL_OP_SIZE_WRITE_ADD,
	MARSHAL_OP_SIZE_WRITE_SUBTRACT,
	MARSHAL_OP_SIZE_WRITE_MULT,
	MARSHAL_OP_SIZE_WRITE_MULT_ADD,
	MARSHAL_OP_SIZE_WRITE_MULT_SUBTRACT,
	MARSHAL_OP_SIZE_WRITE_DIVIDE,
	MARSHAL_OP_SIZE_WRITE_DIVIDE_ADD,
	MARSHAL_OP_SIZE_WRITE_DIVIDE_SUBTRACT,
	MARSHAL_OP_CONVERT_NUMBER_MARSHAL_TO_MARSHAL,
	MARSHAL_OP_CONVERT_NUMBER_MEMORY_TO_MARSHAL,
	MARSHAL_OP_CONVERT_NUMBER_MARSHAL_TO_MEMORY,
	MARSHAL_OP_CONVERT_NUMBER_MEMORY_TO_MEMORY,
	MARSHAL_OP_CONVERT_NUMBER_WITH_PARAM_MARSHAL_TO_MARSHAL,
	MARSHAL_OP_CONVERT_NUMBER_WITH_PARAM_MEMORY_TO_MARSHAL,
	MARSHAL_OP_CONVERT_NUMBER_WITH_PARAM_MARSHAL_TO_MEMORY,
	MARSHAL_OP_CONVERT_NUMBER_WITH_PARAM_MEMORY_TO_MEMORY,
	MARSHAL_OP_CONVERT_EXPRESSION_INTEGER_MARSHAL_TO_MARSHAL,
	MARSHAL_OP_CONVERT_EXPRESSION_INTEGER_MEMORY_TO_MARSHAL,
	MARSHAL_OP_CONVERT_EXPRESSION_INTEGER_MARSHAL_TO_MEMORY,
	MARSHAL_OP_CONVERT_EXPRESSION_INTEGER_MEMORY_TO_MEMORY,
	MARSHAL_OP_CONVERT_EXPRESSION_DOUBLE_MARSHAL_TO_MARSHAL,
	MARSHAL_OP_CONVERT_EXPRESSION_DOUBLE_MEMORY_TO_MARSHAL,
	MARSHAL_OP_CONVERT_EXPRESSION_DOUBLE_MARSHAL_TO_MEMORY,
	MARSHAL_OP_CONVERT_EXPRESSION_DOUBLE_MEMORY_TO_MEMORY,
	MARSHAL_OP_CONVERT_TO_TEXT,
	MARSHAL_OP_CONVERT_STRUCT,
	MARSHAL_OP_CONVERT_UNORDERD_ENUM_TO_NUMBER_FROM,
	MARSHAL_OP_CONVERT_UNORDERD_ENUM_TO_NUMBER_TO,
	MARSHAL_OP_CONVERT_NUMBER_TO_SLOT_FROM,
	MARSHAL_OP_CONVERT_NUMBER_TO_SLOT_TO,
	MARSHAL_OP_CONVERT_INTEGER_TO_SLOT,
	MARSHAL_OP_CONVERT_TEXT_TO_SLOT,
	MARSHAL_OP_MEMCPY_NULL_TERMINATED,
	MARSHAL_OP_MEMCPY_1X,
	MARSHAL_OP_MEMCPY_2X,
	MARSHAL_OP_MEMCPY_4X,
	MARSHAL_OP_MEMCPY_8X,
	MARSHAL_OP_MEMCPY_256X,
	MARSHAL_OP_MEMSET,
	MARSHAL_OP_JUMP,
	MARSHAL_OP_DEBUG_OFFSET,
	MARSHAL_OP_DYNAMIC_START,
	MARSHAL_OP_CONVERT_ENUM_TO_ENUM = MARSHAL_OP_DYNAMIC_START,
	MARSHAL_OP_MEMSET_INIT,
	MARSHAL_OP_UNION_SELECT_MARSHAL,
	MARSHAL_OP_UNION_SELECT_MEMORY_INSIDE,
	MARSHAL_OP_UNION_SELECT_MEMORY_OUTSIDE,
	MARSHAL_OP_COUNT
}MarshalTransformInstruction;

/*
size_t marshal_convert_text_length(MarshalHandleHeader *h, uint8 *data, uint array, MarshalTypeID type)

size_t marshal_convert_text(char *text_buffer, size_t buffer_size, MarshalHandleHeader *h, uint8 *data, uint array, MarshalTypeID type)
*/

extern uint32 mararshal_transform_execute_instruction_size_table[MARSHAL_OP_DYNAMIC_START];

