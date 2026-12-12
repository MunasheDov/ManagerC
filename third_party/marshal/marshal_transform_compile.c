
#include <string.h>
#include "forge.h"
#include "marshal.h"


#ifdef DEPRECATED
/*

-each type to type is a function.
-functions link to functions.


*/
 


/*
				if(((type_to < MARSHAL_TYPE_END_OF_NUMBERS || type_to == MARSHAL_TYPE_TEXT || MARSHAL_TYPE_IS_ENUM(type_to)) && 
				   (type_from < MARSHAL_TYPE_END_OF_NUMBERS || MARSHAL_TYPE_IS_ENUM(type_from))) ||
				   (type_from == MARSHAL_TYPE_TEXT && type_to == MARSHAL_TYPE_TEXT) ||
				   (type_from < MARSHAL_TYPE_END_OF_KNOWN && type_from == type_to))

-Number to number
-Number to text
-Number to enum
-enum to text
-enum to number
*/


char *marshal_transform_instruction_names[MARSHAL_TIS_COUNT] = {"MARSHAL_TIS_END", /* end operation */
																"MARSHAL_TIS_SKIP", /* sipp writing */
																"MARSHAL_TIS_MEMSET", /* Set memory to ZERO */
																"MARSHAL_TIS_MEMCPY_FROM_SOURCE",
																"MARSHAL_TIS_MEMCPY_FROM_DEFAULT",
																"MARSHAL_TIS_MEMCPY_FROM_INSTRUCTIONS",
																"MARSHAL_TIS_TYPE_CONVERT",
																"MARSHAL_TIS_TYPE_CONVERT_VECTOR",
																"MARSHAL_TIS_DYNAMIC",
																"MARSHAL_TIS_DYNAMIC_STRUCT",
																"MARSHAL_TIS_TYPE_TO_TEXT_BUFFER",
																"MARSHAL_TIS_TYPE_TO_TEXT_POINTER",
																"MARSHAL_TIS_VALUE_TO_ENUM",
																"MARSHAL_TIS_ENUM_TO_VALUE",
																"MARSHAL_TIS_ENUM_TO_ENUM"};


uint marshal_transform_compress(uint8 *buffer, uint8 *bits, uint shift, size_t value)
{
	if(value != 0)
	{
		if(value <= 256)
		{
			*bits |= 1 << shift;
			*buffer++ = (uint8)(value - 1);
			return 1;
		}else if(value <= 256 * 256 - 1)
		{
			*bits |= 2 << shift;
			*buffer++ = (uint8)(value & 0xFF);
			*buffer++ = (uint8)(value >> 8);
			return 2;
		}else
		{				
			*bits |= 3 << shift;
			*buffer++ = (uint8)(value & 0xFF);
			*buffer++ = (uint8)((value >> 8) & 0xFF);
			*buffer++ = (uint8)((value >> 16) & 0xFF);
			*buffer++ = (uint8)((value >> 24) & 0xFF);
			return 4;
		}
	}
	return 0;
}



extern void (*marshal_generated_lookup_table[])(void *read, void *write, MarshalConvertParam *param);
extern void (*marshal_generated_lookup_table_vector[])(void *read, void *write, MarshalConvertParam *param);

size_t marshal_transform_execute_header_pack(uint8 *buffer, uint8 command, uint8 bits, size_t travel, size_t source_offset, size_t array_length, char *name)
{
	uint8 *header, *b;
#ifdef MARSHAL_INSERT_DEBUG_INSTRUCTIONS 
	*buffer = MARSHAL_TID_NEW_INSTRUCTION;
	header = buffer + 1;
	if(name != NULL)
		while(*name != '\0')
			*header++ = *name++;
	*header++ = '\0';
#else
	header = buffer;
#endif
	b = header + 2;
	header[0] = command;
	header[1] = bits;


#ifdef MARSHAL_TANSFORM_COMPILE_DEBUG_PRINT		
	printf("Encoding op code[%u] %s (%u %u %u) ", (uint)command, marshal_transform_instruction_names[(uint)command], (uint)travel, (uint)source_offset, (uint)array_length);
#endif 
	b += marshal_transform_compress(b, &header[0], 6, travel);
	b += marshal_transform_compress(b, &header[1], 4, source_offset);
	b += marshal_transform_compress(b, &header[1], 6, array_length);
#ifdef MARSHAL_TANSFORM_COMPILE_DEBUG_PRINT		
	printf("op size %u\n",  (uint)(b - buffer));
#endif 
	return b - buffer;
}


void marshal_transform_execute_marshal_to_marshal_type(MarshalHandleHeader *from, MarshalHandleHeader *to, uint array, uint8 *from_pointer, uint8 *to_pointer, uint from_type, uint to_type)
{
	memcpy(to_pointer, from_pointer, array << marshal_type_shift[to_type]);
}

uint marshal_transform_op_size(uint8 *instructions)
{
	uint expand[16] = {0, 1, 2, 4,
						1, 2, 3, 5,
						2, 3, 4, 6,
						4, 5, 6, 8};
	switch(*instructions & 15)
	{
		case MARSHAL_TIS_TYPE_CONVERT :
		case MARSHAL_TIS_TYPE_CONVERT_VECTOR :
		case MARSHAL_TIS_TYPE_TO_TEXT_BUFFER :
			return 1 + expand[*instructions >> 4];
		break;
		case MARSHAL_TIS_DYNAMIC :
		{
			return 4 + expand[*instructions >> 4];
		}
		break;
		case MARSHAL_TIS_DYNAMIC_STRUCT :
		{
			return 6 + expand[*instructions >> 4];
		}
		break;
	}
}



size_t marshal_transform_member_padding(uint8 *buffer, size_t pos, size_t *member_size)
{
	uint test_type;
	size_t alignment;
	const size_t union_alignment[] = {0, 1, 3, 7};
	uint32 size_of32;
	test_type = MARSHAL_STRUCT_MEMBER_TYPE(buffer);
	if(MARSHAL_TYPE_IS_POINTER(test_type)) /* move forward with padding */
	{
		pos += sizeof(void *) - 1;
		pos &= ~(sizeof(void *) - 1);
		*member_size = sizeof(void *); /* we dont support pointer smaller than 32 bits */
	}else
	{
		if(buffer[MARSHAL_MPLO_DATA_SIZE_EXPANDED] & (1 << 3))
			size_of32 = (((size_t)buffer[MARSHAL_MPLO_SIZE_START]) | (((size_t)buffer[MARSHAL_MPLO_SIZE_UNIT]) << 8)) + 1;
		else
			size_of32 = ((size_t)buffer[MARSHAL_MPLO_SIZE_START]) + 1;
		if(test_type < MARSHAL_TYPE_END_OF_KNOWN)
		{
			alignment = marshal_type_size[test_type] - 1;
			pos += alignment;
			pos &= ~alignment;
			*member_size = size_of32;
		}else if(MARSHAL_TYPE_IS_UNION(test_type) || MARSHAL_TYPE_IS_STRUCT(test_type))
		{
			alignment = union_alignment[(size_of32 & 3)];
			pos += alignment;
			pos &= ~alignment; 
			*member_size = size_of32 >> 2;
		}else
		{				
			pos += sizeof(int) - 1; /* Enums */
			pos &= ~(sizeof(int) - 1);
			*member_size = size_of32;
		}
	}
	return pos;
}



 
uint marshal_transform_indirection_data_pack(MarshalHandleHeader *h, 
											 uint8 *out_buffer, 
											 boolean indirection, 
											 MarshalTypeID expected_type,
											 uint32 vector,
											 char *comment_or_layout,
											 boolean memory)
{
	MarshalTypeID type;
	size_t offset;
	uint i, pos = 1, control;
	uint32 union_type_packed;
	out_buffer[0] = 0;
	if(indirection)
		out_buffer[0] |= 1;  
	out_buffer[pos++] = expected_type & 0xFF;
	out_buffer[pos++] = (expected_type >> 8) & 0x3;
	pos += marshal_transform_compress(&out_buffer[pos], out_buffer, 2, vector);
	if(memory && comment_or_layout)
	{
		out_buffer[0] |= 2;  
		memcpy(&out_buffer[pos], comment_or_layout, sizeof(MarshalMemoryLayout));
		pos += sizeof(MarshalMemoryLayout);
	}
	return pos;
}



void marshal_transform_linker(uint8 *instructions, uint32 instruction_count, MarshalTransformWorkOrder *link_table, uint table_size)
{
	size_t skips[4] = {0, 1, 2, 4};
	uint8 *op, op_type, op_read;
	uint i, j, from_type, to_type, offset;
	for(i = 0; i < instruction_count; i++)
	{
		op = &instructions[i];
		op_read = *op++;
		op_type = op_read;			

		if((op_read & 15) == MARSHAL_TIS_DYNAMIC_STRUCT)
		{
			op_read = *op++;
			from_type = (uint)op[0] | (((uint)op_read << 4) & (3 << 8));
			to_type = (uint)op[1] | (((uint)op_read << 6) & (3 << 8));
			offset = 0;
			for(j = 0; j < table_size; j++)
			{
				if(link_table[j].to_type == to_type && link_table[j].from_type == from_type)
				{
				//	offset = link_table[j].implementation_pos;
					op[2] = offset & 0xFF;
					op[3] = (offset >> 8) & 0xFF;
					op[4] = (offset >> 16) & 0xFF;
					break;
				}
			}
			op += 5;
		}
		op += marshal_transform_op_size(op);
	}
}


uint8 *marshal_transform_member_match(uint8 *buffer, MarshalTypeID type, uint indirections, char *name, uint vector, size_t *offset_output, boolean memory_layout)
{
	size_t add, offset, alignment;
	uint32 compare_head, name_head;
	uint8 *end, *b, *n;
	uint i, test_type;

	end = buffer + (MARSHAL_PACK_STRUCT_SIZE_GET(buffer));
	memcpy(&name_head, name, sizeof(uint32));	
	add = 0;
	offset = 0;
	for(buffer = buffer + MARSHAL_STRUCT_HEADER_SIZE(buffer); buffer < end; )
	{		
		b = buffer;
		buffer += marshal_member_skip_sizeof_padding(b, &add, &alignment, memory_layout);
		offset = MARSHAL_ALIGN_TO_MINUS_ONE(offset, alignment);
		n = &b[MARSHAL_MPLO_NAME_START];
		
		memcpy(&compare_head, n, sizeof(uint32));
		if(compare_head == name_head)
		{
			for(i = 4; name[i] != '\0' && name[i] == n[i]; i++);
			if(name[i] == n[i])
			{
				*offset_output = offset;
				return b;
			}
		}
		offset += add;
	}
	return NULL;
}

	

boolean marshal_transform_protected(uint8 *buffer, char *name, uint32 offset)
{
	char *protect = "protect";
	MarshalTypeID type;
	MarshalMemoryLayout *layout;
	uint32 offset_read;
	size_t add;
	uint8 *end;
	uint i;
	for(i = 0; name[i] != '\0' && name[i] == protect[i]; i++);
	if(name[i] == protect[i])
		return TRUE;
	for(i = 0; name[i] != '\0' && name[i] != '_'; i++);
	if(name[i] == '\0')
		return FALSE;
	end	= buffer + (MARSHAL_PACK_STRUCT_SIZE_GET(buffer));
	i++;
	if(name[i] == 'c') /* count */
	{
		for(buffer = buffer + MARSHAL_STRUCT_HEADER_SIZE(buffer); buffer < end; buffer += marshal_member_skip_sizeof(buffer, &add))
		{
			type = MARSHAL_STRUCT_MEMBER_TYPE(buffer);
			if(MARSHAL_TYPE_IS_POINTER(type))
			{
				layout = marshal_member_unpack_layout(buffer);
				memcpy(&offset_read, &layout->counter_offset, sizeof(uint32));
				if(offset_read == offset)
					return TRUE;
			}
		}
	}else if(name[i] == 't') /* type */
	{
		for(buffer = buffer + MARSHAL_STRUCT_HEADER_SIZE(buffer); buffer < end; buffer += marshal_member_skip_sizeof(buffer, &add))
		{
			type = MARSHAL_STRUCT_MEMBER_TYPE(buffer);
			if(MARSHAL_TYPE_IS_UNION(type))
			{
				layout = marshal_member_unpack_layout(buffer);
				memcpy(&offset_read, &layout->type_offset, sizeof(uint32));
				if(offset_read == offset)
					return TRUE;
			}
		}
	}
	return FALSE;
}

MarshalTypeID marshal_transform_union_match(MarshalHandleHeader *union_handle, MarshalTypeID union_type, MarshalHandleHeader *matching_handle, MarshalTypeID matching_type, uint32 *indirection, int32 *select, MarshalTransformWorkOrder *work_order, uint work_order_count)
{
	MarshalStructMember members[256];
	uint member_count;
	uint i;
//	marshal_union_get(union_handle, union_type, NULL, NULL, NULL, &member_count, members, 256, 0);
	member_count = 0;
	for(i = 0; i < member_count && members[i].type != matching_type; i++);
	if(i < member_count)
	{
		*select = (int32)members[i].unit;
		return members[i].type;
	}
	return union_type;
	// Add more conversions
}

MarshalTransformInstructionSet marshal_transform_transfer_instruction(MarshalTypeID type_from, MarshalTypeID type_to, uint vector, uint8 *output_params, uint *output_param_length)
{

	if(MARSHAL_TYPE_IS_STRUCT(type_from))
		return MARSHAL_TIS_DYNAMIC_STRUCT;

	if(MARSHAL_TYPE_IS_ENUM(type_from) && MARSHAL_TYPE_IS_ENUM(type_to))
		return MARSHAL_TIS_ENUM_TO_ENUM;

	if(type_from == type_to)
		return MARSHAL_TIS_MEMCPY_FROM_SOURCE;


	if((type_from < MARSHAL_TYPE_END_OF_NUMBERS || MARSHAL_TYPE_IS_ENUM_ORDERD(type_from)) &&
	   (type_to < MARSHAL_TYPE_END_OF_NUMBERS || MARSHAL_TYPE_IS_ENUM_ORDERD(type_to)))
	{
		if(MARSHAL_TYPE_IS_ENUM_ORDERD(type_from))
			type_from = MARSHAL_TYPE_UINT8;
		if(MARSHAL_TYPE_IS_ENUM_ORDERD(type_to))
			type_to = MARSHAL_TYPE_UINT8;
		if(type_from == type_to)
		{
			return MARSHAL_TIS_MEMCPY_FROM_SOURCE;
		}
		*output_params = (type_from << 4) | type_to;
		(*output_param_length)++;
		if(vector != 1)
			return MARSHAL_TIS_TYPE_CONVERT_VECTOR;
		else
			return MARSHAL_TIS_TYPE_CONVERT;
	}
	if((type_from < MARSHAL_TYPE_END_OF_NUMBERS || MARSHAL_TYPE_IS_ENUM_ORDERD(type_from)) && MARSHAL_TYPE_IS_ENUM_UNORDERD(type_to))
	{
		return MARSHAL_TIS_VALUE_TO_ENUM;
	}
	if(MARSHAL_TYPE_IS_ENUM_UNORDERD(type_from) && (type_to < MARSHAL_TYPE_END_OF_NUMBERS || MARSHAL_TYPE_IS_ENUM_ORDERD(type_to)))
	{
		return MARSHAL_TIS_ENUM_TO_VALUE;
	}
	if(type_to == MARSHAL_TYPE_TEXT)
		return MARSHAL_TIS_TYPE_TO_TEXT_BUFFER;
	return 255;
}

/*
	if(from VOID)
	{
		
	}

*/

void marshal_transform_struct_work_order_add(MarshalTransformWorkOrder *work_order, uint *work_order_count, MarshalTypeID type_from, MarshalTypeID type_to)
{
	uint i;
	for(i = 0; i < *work_order_count; i++)
		if(work_order[i].from_type == type_from || work_order[i].to_type == type_to)
			return;
	if(i < 256)
	{
		work_order[i].from_type = type_from;
		work_order[i].to_type = type_to;
		(*work_order_count)++;
	}
}


uint marshal_transform_struct_instruction(MarshalHandleHeader *from, MarshalTypeID from_id, MarshalHandleHeader *to, MarshalTypeID to_id, uint8 *instruction_array, uint instruction_array_buffer_size, MarshalTransformWorkOrder *work_order, uint *work_order_count, boolean from_memory, boolean to_memory)
{
	void (*convert_func)(void* read, void* write, MarshalConvertParam * param);
	uint8 *buffer_from_base, *buffer_to_base, *buffer_from, *buffer_to, *tmp_from, *end_to, *end_from,  *name_to, *name_from, *instruction_start, *instruction_tmp, *default_data, counter_buffer[8], bits, instructuion, output_params[8];
	uint32 compare_to, compare_from, indirection_from, indirection_to = 0, vector_from, vector_to, vector, unit_from, unit_to;
	MarshalTypeID type_from, type_to, counter_type;
	size_t offset_from, offset_to, member_size_of_from, member_size_of_to = 0, member_alignment_from, member_alignment_to = 0, size, last_write, size_mult = 1, array_length, array_length2;
	size_t default_data_offset, counter_offset = 0;
	uint i, instruction_count, output_params_count;
	int32 select;
	boolean instruction_writen = FALSE;
	char *name, *comment_from, *comment_to;
	void *dummy_pointer;
	union{
		uint32 integer;
		char bytes[4];
	}merge;
	buffer_from = buffer_from_base = marshal_handle_parse_struct_find(from, from_id);
	buffer_to = buffer_to_base = marshal_handle_parse_struct_find(to, to_id);

#ifdef MARSHAL_TANSFORM_COMPILE_DEBUG_PRINT
	printf("\n -------------------- Compiling type %u to %u (%s -> %s) -------------------\n\n", from_id, to_id, marshal_type_name(from, from_id), marshal_type_name(to, to_id));
#endif;
	
	end_to = buffer_to + (MARSHAL_PACK_STRUCT_SIZE_GET(buffer_to));
	end_from = buffer_from + (MARSHAL_PACK_STRUCT_SIZE_GET(buffer_from));
	instruction_start = instruction_array;
	offset_to = 0;
	last_write = 0;
	for(buffer_to += MARSHAL_STRUCT_HEADER_SIZE(buffer_to);; )
	{
		marshal_member_unpack(buffer_to, &type_to, &vector_to, &name, &unit_to, &default_data, &comment_to);
		offset_to = MARSHAL_ALIGN_TO_MINUS_ONE(offset_to, member_alignment_to);


#ifdef MARSHAL_TANSFORM_OFFSET_DEBUG_PRINT
		printf("Offset at %s is %u -  instrcution[%u]\n", name, (uint)offset_to, (uint)(instruction_array - instruction_start));
#endif 


		if(to->memory_layout && marshal_transform_protected(buffer_to_base, &buffer_to[MARSHAL_MPLO_NAME_START], offset_to))
		{
			if(last_write < offset_to)
				instruction_array += marshal_transform_execute_header_pack(instruction_array, MARSHAL_TIS_MEMSET, 0, offset_to - last_write, 0, 0, name);		
			if(default_data == NULL)
				instruction_array += marshal_transform_execute_header_pack(instruction_array, MARSHAL_TIS_SKIP, 0, member_size_of_to, 0, 0, name);
			last_write = offset_to + member_size_of_to;	
		}else if((tmp_from = marshal_transform_member_match(buffer_from, type_to, indirection_to, &buffer_to[MARSHAL_MPLO_NAME_START], 1, &offset_from, from->memory_layout)) != NULL)
		{
#ifdef MARSHAL_TANSFORM_COMPILE_DEBUG_PRINT
			printf("%s:", &buffer_to[MARSHAL_MPLO_NAME_START]);
#endif
			marshal_member_unpack(tmp_from, &type_from, &vector_from, &dummy_pointer, &unit_from, &dummy_pointer, &comment_from);

			if(marshal_transform_type_match(&instruction_array, from, to, 
															to_id, 
															&type_from, 
															&type_to, 
															&indirection_from, 
															&indirection_to,
															comment_to))
			{
				if(MARSHAL_TYPE_IS_STRUCT(type_from))
					marshal_transform_struct_work_order_add(work_order, work_order_count, type_from, type_to);

				instruction_writen = TRUE;
				bits = 0;
				if(type_from == MARSHAL_TYPE_POINTER_NUMBER || MARSHAL_TYPE_IS_UNION(type_from))
					bits |= MARSHAL_TIB_UNKNON_TYPE_FROM;
				if(indirection_from)
					bits |= MARSHAL_TIB_INDIRECTION_FROM;
				if(type_to == MARSHAL_TYPE_POINTER_NUMBER || MARSHAL_TYPE_IS_UNION(type_to))
					bits |= MARSHAL_TIB_UNKNON_TYPE_TO;
				if(indirection_to)
					bits |= MARSHAL_TIB_INDIRECTION_TO;
				
				if(indirection_from || indirection_from)
					vector = 0;

				vector = 0;
				if(!indirection_from)
				{
					vector = vector_from;
					if(!indirection_to && vector > vector_to)
						vector = vector_to;
				}else if(!indirection_to)
					vector = vector_to;


				output_params_count = 0;
				if(bits & (MARSHAL_TIB_UNKNON_TYPE_TO | MARSHAL_TIB_UNKNON_TYPE_FROM))
					instructuion = 0;
				else
					instructuion = marshal_transform_transfer_instruction(type_from, type_to, vector, output_params, &output_params_count);
					
				if(last_write < offset_to)
					instruction_array += marshal_transform_execute_header_pack(instruction_array, MARSHAL_TIS_MEMSET, 0, offset_to - last_write, 0, 0, name);		
				last_write = offset_to + member_size_of_to;	

				instruction_array += marshal_transform_execute_header_pack(instruction_array, instructuion, bits, member_size_of_to, offset_from, vector, name);		
				printf("Bits = %u\n", bits);
				if(from->memory_layout)
				{
					if((bits & MARSHAL_TIB_INDIRECTION_FROM) || (bits & MARSHAL_TIB_UNKNON_TYPE_FROM))
					{
#ifdef MARSHAL_INSERT_DEBUG_INSTRUCTIONS 
						*instruction_array++ = MARSHAL_TID_LAYOUT_FROM;
#endif 
						memcpy(instruction_array, comment_from, sizeof(MarshalMemoryLayout));
						instruction_array += sizeof(MarshalMemoryLayout);
					}
				}
				if(instructuion == MARSHAL_TIS_TYPE_TO_TEXT_BUFFER ||
					instructuion == MARSHAL_TIS_ENUM_TO_VALUE ||
					instructuion == MARSHAL_TIS_VALUE_TO_ENUM ||
					instructuion == MARSHAL_TIS_ENUM_TO_ENUM ||
					instructuion == MARSHAL_TIS_DYNAMIC_STRUCT ||
					((bits & MARSHAL_TIB_INDIRECTION_FROM) && !(bits & MARSHAL_TIB_UNKNON_TYPE_FROM)) ||
					(!from->memory_layout && (bits & MARSHAL_TIB_UNKNON_TYPE_TO)))
				{
#ifdef MARSHAL_INSERT_DEBUG_INSTRUCTIONS 
					*instruction_array++ = MARSHAL_TID_TYPE_FROM;
#endif 
					*instruction_array++ = type_from & 0xFF;
					*instruction_array++ = (type_from >> 8) & 0x3;
				}

				if(to->memory_layout)
				{
					if((bits & MARSHAL_TIB_INDIRECTION_TO) || (bits & MARSHAL_TIB_UNKNON_TYPE_TO))
					{
#ifdef MARSHAL_INSERT_DEBUG_INSTRUCTIONS 
						*instruction_array++ = MARSHAL_TID_LAYOUT_TO;
#endif 
						memcpy(instruction_array, comment_to, sizeof(MarshalMemoryLayout));
						instruction_array += sizeof(MarshalMemoryLayout);
					}
				}

				if(instructuion == MARSHAL_TIS_ENUM_TO_VALUE ||
					instructuion == MARSHAL_TIS_VALUE_TO_ENUM ||
					instructuion == MARSHAL_TIS_ENUM_TO_ENUM ||
					instructuion == MARSHAL_TIS_DYNAMIC_STRUCT ||
					(to->memory_layout && (bits & (MARSHAL_TIB_INDIRECTION_TO | MARSHAL_TIB_UNKNON_TYPE_TO | MARSHAL_TIB_UNKNON_TYPE_FROM))) ||
					(!to->memory_layout && (bits & MARSHAL_TIB_INDIRECTION_TO) && !(bits & MARSHAL_TIB_UNKNON_TYPE_TO)) ||
					(!to->memory_layout && !(bits & MARSHAL_TIB_INDIRECTION_TO) && (bits & MARSHAL_TIB_UNKNON_TYPE_FROM)))
				{
#ifdef MARSHAL_INSERT_DEBUG_INSTRUCTIONS 
					*instruction_array++ = MARSHAL_TID_TYPE_TO;
#endif 
					*instruction_array++ = type_to & 0xFF;
					*instruction_array++ = (type_to >> 8) & 0x3;
				}

				memcpy(instruction_array, output_params, output_params_count);
				instruction_array += output_params_count;
				default_data = NULL;

			}
		}else
			last_write += 0;
		
		if(default_data)
		{
			if(last_write < offset_to)
				instruction_array += marshal_transform_execute_header_pack(instruction_array, MARSHAL_TIS_MEMSET, 0, offset_to - last_write, 0, 0, NULL);					
			instruction_array += marshal_transform_execute_header_pack(instruction_array, 
																	   MARSHAL_TIS_MEMCPY_FROM_DEFAULT, 0,
																	   member_size_of_to, 
																	   marshal_handle_offset_find(to, MARSHAL_BT_STRUCT, &buffer_to[(size_t)buffer_to[MARSHAL_MPLO_SIZE_OF_MEMBER] + MARSHAL_STRUCT_MEMBER_MIN_SIZE]), 0, name);			
			last_write = offset_to + member_size_of_to;
		}

		buffer_to += MARSHAL_STRUCT_MEMBER_SIZE(buffer_to);
		offset_to += member_size_of_to;
		if(buffer_to >= end_to)
			break;
#ifdef MARSHAL_TANSFORM_COMPILE_DEBUG_PRINT		
	//	printf("instruction %u\n", (uint)(instruction_array - instruction_start));
#endif
	}
	if(!instruction_writen)
		return 0;
	if(last_write < offset_to)
		instruction_array += marshal_transform_execute_header_pack(instruction_array, MARSHAL_TIS_MEMSET, 0, offset_to - last_write, 0, 0, NULL);
#ifdef MARSHAL_INSERT_DEBUG_INSTRUCTIONS 
	*instruction_array++ = MARSHAL_TID_NEW_INSTRUCTION;
	*instruction_array++ = '\0';
#endif		
	*instruction_array++ = MARSHAL_TIS_END;
	return instruction_array - instruction_start;
}

MarshalInstructionCache *marshal_transform_create_old(MarshalHandleHeader *from, MarshalHandleHeader *to, MarshalTypeID from_type, MarshalTypeID to_type)
{
	MarshalInstructionCache *cache, tmp_cache;
	uint i, work_orders_count = 0, add, allocation = 1024 - sizeof(MarshalInstructionCache), instruction_count = 0;
	uint8 *instruction_array, instruction_array_buffer[1024];
	MarshalTransformWorkOrder work_orders[256], current_order;	
	cache = &tmp_cache;
	instruction_array = instruction_array_buffer;
	work_orders[0].from_type = from_type;
	work_orders[0].to_type = to_type;
	work_orders_count = 1;
	
	for(i = 0; i < work_orders_count; i++)
	{
		current_order = work_orders[i];
		current_order.offset = instruction_count + MARSHAL_TRANSFORM_WORK_ORDER_HEADER_SIZE;
		while((add = marshal_transform_struct_instruction(from, current_order.from_type, to, current_order.to_type, &instruction_array[instruction_count + MARSHAL_TRANSFORM_WORK_ORDER_HEADER_SIZE], allocation - instruction_count - MARSHAL_TRANSFORM_WORK_ORDER_HEADER_SIZE - sizeof(MarshalInstructionCache), work_orders, &work_orders_count, from->memory_layout, to->memory_layout)) == ~0)
		{
			allocation <<= 1;
			if(instruction_array == instruction_array_buffer)
			{
				cache = malloc(sizeof(MarshalInstructionCache) + allocation);
				*cache = tmp_cache;
				instruction_array = &cache[1];
				memcpy(instruction_array, instruction_array_buffer, 1024);
			}else
			{
				cache = realloc(cache, allocation);
				instruction_array = &cache[1];
			}
		}
		if(add != 0)
		{
			marshal_transform_work_order_pack(&current_order, &instruction_array[instruction_count], add);
			instruction_count += add + MARSHAL_TRANSFORM_WORK_ORDER_HEADER_SIZE;
		}
	}
	if(instruction_count == 0)
	{
		if(instruction_array != instruction_array_buffer)
			free(cache);
		return NULL;
	}
	if(instruction_array == instruction_array_buffer)
	{
		cache = malloc(sizeof(MarshalInstructionCache) + instruction_count);
		*cache = tmp_cache;
		memcpy(&cache[1], instruction_array_buffer, instruction_count);
	}
	cache->instruction_count = instruction_count;
	cache->from_memory = from->memory_layout;
	cache->to_memory = to->memory_layout;
	return cache;
}
void marshal_transform_destroy(MarshalInstructionCache *cache)
{
	free(cache);
}




typedef struct{
	uint8 world_count;
	char *world;
	int8 hello;
	int16 new;
}MyStruct;

void marshal_transform_test()
{
	uint8 instruction_array[256], instruction_count;
	MarshalAllocationID allocation_id_from;
	MarshalAllocationID allocation_id_to;
	MarshalAllocationID allocation_id_array;
	uint8 *buffer_from, *buffer_to, *array_buffer;
	MarshalHandleHeader *from;
	MarshalHandleHeader *to;
	MarshalInstructionCache *cache;
	MyStruct memory_struct;
	uint i;
	char *from_string = /*"typedef struct{\n"
						"int8 a = 47;\n"
						"int16 b;\n"
						"int32 c = 2501;\n"
						"}LeafStruct;\n"*/
						"struct{\n"
						"int8 world[4];\n"
						"int8 hello = 47;\n"
						"int16 old;\n"
					/*	"LeafStruct *array;\n" */
						"}MyStruct;\n"; 
	char *to_string = /* "typedef struct{\n"
						"int8 a;\n"
						"int16 b;\n"
						"int32 c;\n"
						"}LeafStruct;\n"*/
						"struct{\n"
						"uint8 world_count;\n"
						"char *world;\n"
						"int8 hello;\n"
						"int16 new = {101};\n"
					/*	"LeafStruct *array;\n" */
						"}MyStruct;\n";
	int8 values[4] = {1, 1, 3, 8};
	
	from = marshal_parser_from_c_code(from_string, 0, FALSE);
	to = marshal_parser_from_c_code(to_string, 0, TRUE);
	
	marshal_int8_vector_set(from, MARSHAL_ALLOCATION_ROOT_ID, "world", values, 4);

//	buffer_to = marshal_allocation_allocate(to, 1, MARSHAL_TYPE_ROOT_STRUCT, &allocation_id_to, FALSE);
	/*
	array_buffer = marshal_allocation_allocate(from, 10, MARSHAL_TYPE_UINT8, 0, &allocation_id_array, FALSE);
	for(i = 0; i < 10; i++)
		array_buffer[i] = 1 + i;
	marshal_pointer_root_set(from, "array", allocation_id_array);
//	marshal_text_root_set(from, "string", "Hello");*/
	
	marshal_print(to, NULL, FALSE);


	cache = marshal_transform_create(from, to, MARSHAL_TYPE_ROOT_STRUCT, MARSHAL_TYPE_ROOT_STRUCT);

	memory_struct.world = NULL;

	marshal_transform(cache, from, to, NULL, &memory_struct);

	marshal_print(to, NULL, FALSE);
	to += 0;
}

#endif