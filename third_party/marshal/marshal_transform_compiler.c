
#include <string.h>
#include "forge.h"
#include "marshal.h"
#include "marshal_transform_internal.h"



typedef struct{
	uint32 types;
	uint32 position;
}MarshalTransformCompileToDo;

uint8 *marshal_transform_offset(uint8 *instructions, size_t from_offset, size_t to_offset, size_t last_from_offset, size_t last_to_offset)
{
	uint32 u32;
	if(from_offset != last_from_offset)
	{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
		printf("\tOP MARSHAL_OP_FROM_OFFSET32:\n");
#endif

		*instructions++ = MARSHAL_OP_FROM_OFFSET32;
		u32 = from_offset;
		memcpy(instructions, &u32, sizeof(u32));
		instructions += sizeof(u32);
	}
	if(to_offset != last_to_offset)
	{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
		printf("\tOP MARSHAL_OP_TO_OFFSET32:\n");
#endif
		*instructions++ = MARSHAL_OP_TO_OFFSET32;
		u32 = to_offset;
		memcpy(instructions, &u32, sizeof(u32));
		instructions += sizeof(u32);
	}
	return instructions;
}

uint8 *marshal_transform_execute_read_size(uint8 *instructions, uint8 read, uint32 *output)
{
	uint32 u32;
	uint16 u16;
	switch(read & 3)
	{	
		case 0 :
			*output = 0;
		break;
		case 1 :
			*output = 1 + (uint32)*instructions++;
		break;
		case 2 :
			memcpy(&u16, instructions, sizeof(uint16));
			*output = (uint32)u16;
			instructions += sizeof(uint16);
		break;
		case 3 :
			memcpy(&u32, instructions, sizeof(uint32));
			*output = (uint32)u32;
			instructions += sizeof(uint32);
		break;
	}
	return instructions;
}

uint8 *marshal_transform_execute_write_size(uint8 *instructions, uint8 *header, uint shift,  uint32 value)
{
	uint32 u32;
	uint16 u16;

	if(value <= 1 << 8)
	{
		if(value != 0)
		{
			*instructions = value - 1;
			*header += 1 << shift;
			return ++instructions;
		}else
			return instructions;
	}else if(value <= 1 << 16)
	{
		u16 = (uint16)value;
		memcpy(instructions, &u16, sizeof(uint16));
		return instructions + sizeof(uint16);
	}
	u32 = (uint32)value;
	memcpy(instructions, &u32, sizeof(uint32));
	return instructions + sizeof(uint32);
}

size_t marshal_transform_compiler_memory_size(uint8 *layout_instructions)
{
	uint i, count;
	uint32 u32;
	uint16 u16;
	uint8 *p;
	count = *layout_instructions;
	if(count == 0)
		return 1;
	p = &layout_instructions[2];
	switch(layout_instructions[1])
	{
		case 0 :
			for(i = 0; i < count; i++)
			{
				p++;
				p += p[0] + 2;
			}
		break;
		case 1 :
			for(i = 0; i < count; i++)
			{
				memcpy(&u16, p, sizeof(u16));
				p += sizeof(u16);
				p += p[0] + 2;
			}
		break;
		case 2 :
			for(i = 0; i < count; i++)
			{
				memcpy(&u32, p, sizeof(u32));
				p += sizeof(u32);
				p += p[0] + 2;
			}
		break;
	}
	return  p - layout_instructions;
}

typedef enum{
	MARSHAL_TCMC_STRUCT,
	MARSHAL_TCMC_NUMBERS,
	MARSHAL_TCMC_TEXT,
	MARSHAL_TCMC_UNION,
	MARSHAL_TCMC_ID
}MarshalTransformCompilerMatchCategory;


uint8 *marshal_transform_compiler_match(uint8 *struct_from, size_t struct_from_size, uint8 *struct_to_member, uint32 *member_id, MarshalParserLayoutStructMember *member_from, MarshalParserLayoutStructMember *member_to)
{
	size_t struct_to_size, i, j, k, offset_to, offset_from, add, counter;
	uint32 type_to, vector_to, unit_to, type_from, vector_from, unit_from;
	uint score, best = 0;
	uint8 *found = NULL;
	MarshalTransformCompilerMatchCategory category;
	char *name_to, *name_from, *c;
	void *default_value, *def;

	marshal_member_unpack(struct_to_member, &type_to, &vector_to, &name_to, &unit_to, NULL, NULL, &c);

	if(MARSHAL_TYPE_IS_STRUCT(type_to))
	{
		member_to->indirection_count = 1;
		category = MARSHAL_TCMC_STRUCT;
	} else if(type_to < MARSHAL_TYPE_END_OF_NUMBERS || MARSHAL_TYPE_IS_ENUM(type_to))
	{
		member_to->indirection_count = 0;
		category = MARSHAL_TCMC_NUMBERS;
	} else if(type_to == MARSHAL_TYPE_POINTER_NUMBER)
	{
		member_to->indirection_count = 1;
		category = MARSHAL_TCMC_NUMBERS;
	} else if(type_to == MARSHAL_TYPE_TEXT)
	{
		member_to->indirection_count = 0;
		category = MARSHAL_TCMC_TEXT;
	} else if(type_to == MARSHAL_TYPE_POINTER_TEXT)
	{
		member_to->indirection_count = 1;
		type_to = MARSHAL_TYPE_TEXT;
		category = MARSHAL_TCMC_TEXT;
	}else if(MARSHAL_TYPE_IS_UNION(type_to))		
	{
		member_to->indirection_count = 1;
		category = MARSHAL_TCMC_UNION;
	}else if(type_to == MARSHAL_TYPE_ID)
	{
		member_to->indirection_count = 0;
		category = MARSHAL_TCMC_ID;
	}
	else
		return NULL;

	offset_from = 0;
	for(i = counter = 0; i < struct_from_size; i += add)
	{
		score = 0;
		add = marshal_member_unpack(&struct_from[i], &type_from, &vector_from, &name_from, &unit_from, NULL, NULL, &c);
		for(k = 0; name_to[k] == name_from[k] && name_to[k] != '\0'; k++);
		if(name_to[k] == name_from[k])
			score += 2;
		if((unit_to != 0 && unit_to == unit_from))
			score++;
		if(score > best)
		{
			if(MARSHAL_TYPE_IS_UNION(type_from))
			{
				member_from->type = type_from;
				member_from->indirection_count = MARSHAL_TYPE_IS_POINTER(type_from);
				member_from->vector.values.integer[1] = 1;
				member_from->offset = offset_from;
				found = &struct_from[i];
				best = score;
				*member_id = counter;
			}else
			{
				switch(category)
				{
					case MARSHAL_TCMC_STRUCT :
						if(MARSHAL_TYPE_IS_STRUCT(type_from))
						{
							member_from->type = type_from;
							member_from->indirection_count = 1;
							member_from->vector.values.integer[1] = vector_from;
							member_from->offset = offset_from;
							found = &struct_from[i];
							best = score;
							*member_id = counter;
						}
					break;
					case MARSHAL_TCMC_NUMBERS :
						if(type_from < MARSHAL_TYPE_END_OF_NUMBERS || type_from == MARSHAL_TYPE_POINTER_NUMBER || MARSHAL_TYPE_IS_ENUM(type_from))
						{
							member_from->type = type_from;
							member_from->vector.values.integer[1] = vector_from;
							member_from->indirection_count = type_from == MARSHAL_TYPE_POINTER_NUMBER;
							member_from->offset = offset_from;
							found = &struct_from[i];
							best = score;
							*member_id = counter;
						}
					break;
					case MARSHAL_TCMC_TEXT:
						if(type_from != MARSHAL_TYPE_ID && !MARSHAL_TYPE_IS_STRUCT(type_from))
						{
							member_from->type = type_from;
							member_from->indirection_count = MARSHAL_TYPE_IS_POINTER(type_from);
							member_from->vector.values.integer[1] = vector_from;
							member_from->offset = offset_from;
							found = &struct_from[i];
							best = score;
							*member_id = counter;
						}
					break;
					case MARSHAL_TCMC_UNION:
						member_from->type = type_from;
						member_from->indirection_count = 1;
						member_from->vector.values.integer[1] = vector_from;
						member_from->offset = offset_from;
						found = &struct_from[i];
						best = score;
						*member_id = counter;
					break;
					case MARSHAL_TCMC_ID:
						if(type_from == MARSHAL_TYPE_ID)
						{
							member_from->type = type_from;
							member_from->indirection_count = 0;
							member_from->vector.values.integer[1] = vector_from;
							member_from->offset = offset_from;
							found = &struct_from[i];
							best = score;
							*member_id = counter;
						}
					break;
				}
			}
		}
		if(type_from < MARSHAL_TYPE_CUSTOM_ID_START)
			offset_from += vector_from << marshal_type_shift[type_from];
		else if(type_from & 2)
			offset_from += 1; // Enum FIX ME
		else
			offset_from += sizeof(uint32); // Struct or union
		counter++;
	}
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
	printf("Member %s matched to: ", name_to);
#endif
	if(found != NULL)
	{
		if(member_from->type == MARSHAL_TYPE_POINTER_TEXT)
			member_from->type = MARSHAL_TYPE_TEXT;

		member_to->type = type_to;
		member_to->vector.values.integer[1] = vector_to;
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
		printf("%s ", MARSHAL_STRUCT_MEMBER_NAME(found));
		if(member_from->type < 64)
			printf("%s ->", marshal_type_names[member_from->type]);
		else
			printf("%u ->", member_from->type);
		if(type_to < 64)
			printf("%s\n", marshal_type_names[type_to]);
		else
			printf("%u\n", type_to);
#endif
	}
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
	else
		printf("Nothing\n");
#endif
	return found;
}
void marshal_transform_compiler_select_type(MarshalHandleHeader *from, 
										MarshalParserLayoutStructMember *member_from, 
										MarshalHandleHeader *to, 
										MarshalParserLayoutStructMember *member_to,
										boolean from_is_layout, 
										boolean to_is_layout)
{

	if(MARSHAL_TYPE_IS_ENUM_ORDERD(member_from->type) &&
		(MARSHAL_TYPE_IS_ENUM_ORDERD(member_to->type) ||
			member_to->type < MARSHAL_TYPE_END_OF_NUMBERS ||
			member_to->type == MARSHAL_TYPE_POINTER_NUMBER))
	{
		if(from_is_layout)
			member_from->type = MARSHAL_TYPE_INT32;
		else
			member_from->type = MARSHAL_TYPE_UINT8;
	}
	if(MARSHAL_TYPE_IS_ENUM_ORDERD(member_to->type) &&
		(MARSHAL_TYPE_IS_ENUM_ORDERD(member_from->type) ||
			member_from->type < MARSHAL_TYPE_END_OF_NUMBERS ||
			member_from->type == MARSHAL_TYPE_POINTER_NUMBER))
	{
		if(to_is_layout)
			member_to->type = MARSHAL_TYPE_INT32;
		else
			member_to->type = MARSHAL_TYPE_UINT8;
	}

}

uint32 marshal_transform_compiler_length(MarshalParserLayoutStructMember *member, boolean is_layout)
{
	uint i, j, length = 1;
	if(member->indirection_count != 0)
	{
		if(is_layout)
		{
			for(i = 0; i < member->dimentions; i++)
			{
				if(member->indirection_expression[i].type == MARSHAL_PCT_FIXED_INTEGER)
					length *= member->indirection_expression[i].values.integer[1];
				else
					return 0;
			}
			return length;
		}
		return 0;
	} else if(member->vector.type == MARSHAL_PCT_FIXED_INTEGER)
		return (uint)member->vector.values.integer[1];
	return 0;
}

uint8 *marshal_transform_compiler_indirection_from_layout(uint8 *instructions, MarshalParserLayoutStructMember *member_from, MarshalTypeID *output_type)
{
	uint32 fixed_number, u32;
	uint i;
	uint8 command;
	*output_type = member_from->type;
	if(member_from->indirection_count != 0)
	{
		for(i = 0; i < member_from->dimentions; i++)
		{
			if(member_from->indirection_expression[i].type == MARSHAL_PCT_FIXED_INTEGER)
			{
				*instructions++ = MARSHAL_OP_SIZE_CLAMP;
				*instructions++ = (uint8)i;
				u32 = member_from->indirection_expression[i].values.integer[0];
				memcpy(instructions, &u32, sizeof(uint32));
				instructions += sizeof(uint32);
			}else
			{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
				printf("\tOP MARSHAL_OP_SIZE_LOOKUP:\n");
#endif
				command = MARSHAL_OP_SIZE_LOOKUP;
				if(member_from->indirection_expression[i].add)
					command += MARSHAL_OP_SIZE_LOOKUP_ADD - MARSHAL_OP_SIZE_LOOKUP;
				else if(member_from->indirection_expression[i].subtract)
					command += MARSHAL_OP_SIZE_LOOKUP_SUBTRACT - MARSHAL_OP_SIZE_LOOKUP;

				if(member_from->indirection_expression[i].mult)
					command += MARSHAL_OP_SIZE_LOOKUP_MULT - MARSHAL_OP_SIZE_LOOKUP;
				else if(member_from->indirection_expression[i].divide)
					command += MARSHAL_OP_SIZE_LOOKUP_DIVIDE - MARSHAL_OP_SIZE_LOOKUP;
				*instructions++ = command;
				*instructions++ = member_from->indirection_expression[i].read_type | (i << 4);
				memcpy(instructions, &member_from->indirection_expression[i].read_offset, sizeof(int32));
				instructions += sizeof(int32);
				if(member_from->indirection_expression[i].mult || member_from->indirection_expression[i].divide)
				{
					memcpy(instructions, &member_from->indirection_expression[i].values.integer[0], sizeof(int64));
					instructions += sizeof(int64);
				}
				if(member_from->indirection_expression[i].add || member_from->indirection_expression[i].subtract)
				{
					memcpy(instructions, &member_from->indirection_expression[i].values.integer[1], sizeof(int64));
					instructions += sizeof(int64);
				}
			}
		}
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
		printf("\tOP MARSHAL_OP_FROM_INDIRECT_POINTER:\n");
#endif
		*instructions++ = MARSHAL_OP_FROM_INDIRECT_POINTER;
	}
	return instructions;
}

uint8 *marshal_transform_compiler_indirection_from_marshal(uint8 *instructions, MarshalParserLayoutStructMember *member_from, MarshalTypeID *output_type, MarshalHandleHeader *h)
{
	uint32 u32;
	uint16 u16;
	uint i;
	*output_type = member_from->type;
	if(member_from->indirection_count != 0)
	{
		if(member_from->type == MARSHAL_TYPE_POINTER_NUMBER)
		{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
			printf("\tOP MARSHAL_OP_FROM_INDIRECT_MARSHAL_NUMBERS:\n");
#endif
			*instructions++ = MARSHAL_OP_FROM_INDIRECT_MARSHAL_NUMBERS;
		}else if(member_from->type == MARSHAL_TYPE_TEXT)
		{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
			printf("\tOP MARSHAL_OP_FROM_INDIRECT_MARSHAL_TYPED:\n");
#endif
			*instructions++ = MARSHAL_OP_FROM_INDIRECT_MARSHAL_TYPED;
			u16 = member_from->type;
			memcpy(instructions, &u16, sizeof(uint16));
			instructions += sizeof(uint16);
			u32 = 1;
			memcpy(instructions, &u32, sizeof(uint32));
			instructions += sizeof(uint32);
		}else if(MARSHAL_TYPE_IS_STRUCT(member_from->type))
		{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
			printf("\tOP MARSHAL_OP_FROM_INDIRECT_MARSHAL_TYPED:\n");
#endif
			*instructions++ = MARSHAL_OP_FROM_INDIRECT_MARSHAL_TYPED;
			u16 = member_from->type;
			memcpy(instructions, &u16, sizeof(uint16));
			instructions += sizeof(uint16);
			u32 = marshal_struct_unpack_sizeof(marshal_handle_parse_struct_find(h, member_from->type));
			memcpy(instructions, &u32, sizeof(uint32));
			instructions += sizeof(uint32);
		}
	}
	return instructions;
}



uint8 *marshal_transform_compiler_indirection_to_layout(uint8 *instructions, MarshalParserLayoutStructMember *member_to, uint32 *output_length, MarshalTypeID *output_type, MarshalTypeID input_type, boolean input_indirection, MarshalHandleHeader *h)
{
	uint32 fixed_number, length, u32;
	uint8 command, *memory_layout;
	uint i;
	*output_type = member_to->type;

	if(member_to->indirection_count != 0)
	{
		if(member_to->dimentions > 8)
			member_to->dimentions += 0;

		for(i = 0; i < member_to->dimentions; i++)
		{
			if(member_to->indirection_expression[i].type == MARSHAL_PCT_FIXED_INTEGER)
			{
			}else
			{
				command = MARSHAL_OP_SIZE_WRITE;
				if(member_to->indirection_expression[i].add)
					command += MARSHAL_OP_SIZE_WRITE_ADD - MARSHAL_OP_SIZE_WRITE;
				else if(member_to->indirection_expression[i].subtract)
					command += MARSHAL_OP_SIZE_WRITE_SUBTRACT - MARSHAL_OP_SIZE_WRITE;
				if(member_to->indirection_expression[i].mult)
					command += MARSHAL_OP_SIZE_WRITE_MULT - MARSHAL_OP_SIZE_WRITE;
				else if(member_to->indirection_expression[i].divide)
					command += MARSHAL_OP_SIZE_WRITE_DIVIDE - MARSHAL_OP_SIZE_WRITE;

#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
				printf("\tOP MARSHAL_OP_SIZE_WRITE (%u):\n", (uint)command);
#endif
				*instructions++ = command;
				*instructions++ = member_to->indirection_expression[i].read_type | (i << 4);
				memcpy(instructions, &member_to->indirection_expression[i].read_offset, sizeof(int32));
				instructions += sizeof(int32);
				if(member_to->indirection_expression[i].add || member_to->indirection_expression[i].subtract)
				{
					memcpy(instructions, &member_to->indirection_expression[i].values.integer[1], sizeof(int64));
					instructions += sizeof(int64);
				}
				if(member_to->indirection_expression[i].mult || member_to->indirection_expression[i].divide)
				{
					memcpy(instructions, &member_to->indirection_expression[i].values.integer[0], sizeof(int64));
					instructions += sizeof(int64);
				}
			}
		}
		if(member_to->type >= 64)
		{
			MarshalParserLayoutStructHeader header_to;
			uint8 *layout_to;
			layout_to = marshal_parser_layout_type_find(h->memory_layout, member_to->type);
			layout_to = marshal_parser_layout_header_unpack(layout_to, &header_to);
			length = (uint32)header_to.size.values.integer[0];
		}else if(member_to->type < MARSHAL_TYPE_CUSTOM_ID_START)
		{
			length = marshal_type_size[member_to->type];
		}else
			length = 1;

		if(input_indirection)
		{
			if(MARSHAL_TYPE_IS_STRUCT(input_type))
			{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
				printf("\tOP MARSHAL_OP_ALLOCATE_MEMORY_STRUCT_DEFER\n");
#endif
				*instructions++ = MARSHAL_OP_ALLOCATE_MEMORY_STRUCT_DEFER;
			}else
			{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
				printf("\tOP MARSHAL_OP_ALLOCATE_MEMORY_DEFER\n");
#endif
				*instructions++ = MARSHAL_OP_ALLOCATE_MEMORY_DEFER;
			}
			u32 = 0;
			if(input_type != MARSHAL_TYPE_POINTER_NUMBER)
				u32 |= input_type;
			u32 |= *output_type << 16;
			memcpy(instructions, &u32, sizeof(uint32));
			instructions += sizeof(uint32);
		}else
		{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
			printf("\tOP MARSHAL_OP_ALLOCATE_MEMORY\n");
#endif
			*instructions++ = MARSHAL_OP_ALLOCATE_MEMORY;
		}
		
		memcpy(instructions, &length, sizeof(uint32));
		instructions += sizeof(uint32);

	//	*fail_jump = instructions;
	//	instructions++;
		member_to->indirection_expression[i];
		for(i = 0; i < member_to->dimentions; i++)
		{
			if(member_to->indirection_expression[i].type != MARSHAL_PCT_FIXED_INTEGER)
			{
			//	printf(" To Do: PACK WRITE INDIRECTION EXPRESSION %u %u\n", i);
			}
		}
		*output_length = 0;
	} else
	{
		if(member_to->vector.type == MARSHAL_PCT_FIXED_INTEGER)
		{
			*output_length = (uint)member_to->vector.values.integer[1];
		} // else assume there is space in flexible arrays;
	}
	return instructions;
}

uint8 *marshal_transform_compiler_indirection_to_marshal(uint8 *instructions, MarshalParserLayoutStructMember *member_to, uint32 *output_length,  MarshalTypeID *output_type, MarshalTypeID input_type, boolean input_indirection, MarshalHandleHeader *h)
{
	uint32 fixed_number, length, u32;
	uint8 command;
	uint i;
	*output_type = member_to->type;
	*output_length = 0;
	if(member_to->indirection_count != 0)
	{
		if(member_to->type >= 64)
		{
			length = marshal_struct_unpack_sizeof(marshal_handle_parse_struct_find(h, member_to->type));
		}else if(member_to->type < MARSHAL_TYPE_CUSTOM_ID_START)
		{
			length = marshal_type_size[member_to->type];
		}else
			length = 1;


		u32 = 0;
		if(input_type != MARSHAL_TYPE_POINTER_NUMBER)
			u32 |= input_type;
		if(*output_type != MARSHAL_TYPE_POINTER_NUMBER)
			u32 |= *output_type << 16;
		else
			u32 |= u32 << 16;
		if(input_indirection)
		{
			if(MARSHAL_TYPE_IS_STRUCT(input_type))
			{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
				printf("\tOP MARSHAL_OP_ALLOCATE_MEMORY_MARSHAL_DEFER\n");
#endif
				*instructions++ = MARSHAL_OP_ALLOCATE_MARSHAL_STRUCT_DEFER;
				memcpy(instructions, &u32, sizeof(uint32));
				instructions += sizeof(uint32);
			}else
			{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
				printf("\tOP MARSHAL_OP_ALLOCATE_MEMORY_DEFER\n");
#endif
				*instructions++ = MARSHAL_OP_ALLOCATE_MARSHAL_DEFER;
			}
		}else
		{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
			printf("\tOP MARSHAL_OP_ALLOCATE_MARSHAL\n");
#endif
			*instructions++ = MARSHAL_OP_ALLOCATE_MARSHAL;
		}
		memcpy(instructions, &u32, sizeof(uint32));
		instructions += sizeof(uint32);
		memcpy(instructions, &length, sizeof(uint32));
		instructions += sizeof(uint32);
	} else
	{
		if(member_to->vector.type == MARSHAL_PCT_FIXED_INTEGER)
		{
			*output_length = (uint)member_to->vector.values.integer[1];
		} // else assume there is space in flexible arrays;
	}
	return instructions;
}



uint8 *marshal_transform_compiler_size(uint8 *instructions, uint32 length_from, uint32 length_to, MarshalTypeID from_type, MarshalTypeID to_type, uint32 *length_limit)
{
	uint32 u32, convert;
	uint16 u16 = 0;

	*length_limit = 1;
	if(to_type == MARSHAL_TYPE_TEXT)
	{
		if(from_type == MARSHAL_TYPE_TEXT)
		{
			if(length_to == 0)
			{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
				printf("\tOP MARSHAL_OP_SIZE_STRING:\n");
#endif
				*instructions++ = MARSHAL_OP_SIZE_STRING;
			}else if(length_from == 0)
			{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
				printf("\tOP MARSHAL_OP_SIZE_STRING:\n");
#endif
				*instructions++ = MARSHAL_OP_SIZE_STRING;
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
				printf("\tOP MARSHAL_OP_SIZE_CLAMP:\n");
#endif
				*instructions++ = MARSHAL_OP_SIZE_CLAMP;
				memcpy(instructions, &length_to, sizeof(uint32));
				*length_limit = length_to;
				instructions += sizeof(uint32);
			}else
			{
				if(length_from < length_to)
					u32 = length_from;
				else
					u32 = length_to;
				if(u32 > 1)
				{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
					printf("\tOP MARSHAL_OP_SIZE_SET: %u (text)\n", u32);
#endif
					*instructions++ = MARSHAL_OP_SIZE_SET;
					memcpy(instructions, &u32, sizeof(uint32));
					instructions += sizeof(uint32);
				}
			}
		}else
		{
			if(length_from > 1)
			{
				u32 = length_from;
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
				printf("\tOP MARSHAL_OP_SIZE_SET: %u (text)\n", u32);
#endif
				*instructions++ = MARSHAL_OP_SIZE_SET;
				memcpy(instructions, &u32, sizeof(uint32));
				instructions += sizeof(uint32);
			}
			if(length_to == 0)
			{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
				printf("\tOP MARSHAL_OP_SIZE_STRING_CONVERT:\n");
#endif
				*instructions++ = MARSHAL_OP_SIZE_STRING_CONVERT;
			}else
			{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
				printf("\tOP MARSHAL_OP_ALLOC_SET:\n");
#endif
				*instructions++ = MARSHAL_OP_ALLOC_SET;
				u32 = length_to;
				memcpy(instructions, &u32, sizeof(uint32));
				instructions += sizeof(uint32);
			}
		}
		if(length_to != 0)
			*length_limit = length_to;
		return instructions;
	}


#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
	printf("\t - Size from %u to to %u\n", length_from, length_to);
#endif
	if(length_to != 0 && length_from == 0)
	{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
		printf("\tOP MARSHAL_OP_SIZE_CLAMP: (%u)\n", length_to);
#endif
		*instructions++ = MARSHAL_OP_SIZE_CLAMP;
		memcpy(instructions, &length_to, sizeof(uint32));
		*length_limit = length_to;
		instructions += sizeof(uint32);
		return instructions;
	}
	if(length_from != 0)
	{
		if(length_from > length_to && length_to != 0)
			u32 = length_to;
		else
			u32 = length_from;
		if(u32 != 0)
			*length_limit = u32;
		else
			*length_limit = 1;
		if(u32 > 1)
		{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
			printf("\tOP MARSHAL_OP_SIZE_SET: %u\n", u32);
#endif
			*instructions++ = MARSHAL_OP_SIZE_SET;
			memcpy(instructions, &u32, sizeof(uint32));
			instructions += sizeof(uint32);
		}
		return instructions;
	}
	return instructions;
}



uint marshal_transform_compiler_transfer_expression(uint8 *instructions, MarshalParserLayoutStructMember *member_from, MarshalParserLayoutStructMember *member_to, uint8 convert, boolean from_is_layout, boolean to_is_layout)
{
	uint8 convesion_instruction;
	uint64 values[MARSHAL_TIEP_COUNT] = {1, 1, 0, 0, 1, 1}; // MULT, DIV, ADD, SUB, MULT, DIV
	double value_a, value_b;
	if(member_from->expression.type != MARSHAL_PCT_FIXED_INTEGER ||
		member_to->expression.type != MARSHAL_PCT_FIXED_INTEGER)
	{
		if((convert & 0x0F) < MARSHAL_TYPE_END_OF_INTEGERS &&
			(convert >> 4) < MARSHAL_TYPE_END_OF_INTEGERS && 
			member_from->expression.type != MARSHAL_PCT_DOUBLE_COMPUTE &&
			member_to->expression.type != MARSHAL_PCT_DOUBLE_COMPUTE)
		{
			if(member_from->expression.type == MARSHAL_PCT_INTEGER_COMPUTE)
			{
				if(member_from->expression.mult)
					values[MARSHAL_TIEP_FIRST_MULT] = member_from->expression.values.integer[0];
				if(member_from->expression.divide)
					values[MARSHAL_TIEP_FIRST_DIV] = member_from->expression.values.integer[0];
				if(member_from->expression.add)
					values[MARSHAL_TIEP_ADD] = member_from->expression.values.integer[1];
				if(member_from->expression.subtract)
					values[MARSHAL_TIEP_SUBTRACT] = member_from->expression.values.integer[1];
			}
			if(member_to->expression.type == MARSHAL_PCT_INTEGER_COMPUTE)
			{
				if(member_to->expression.mult)
					values[MARSHAL_TIEP_SECOND_DIV] = member_to->expression.values.integer[0];
				if(member_to->expression.divide)
					values[MARSHAL_TIEP_SECOND_MULT] = member_to->expression.values.integer[0];
				if(member_to->expression.add)
					values[MARSHAL_TIEP_SUBTRACT] += member_to->expression.values.integer[1];
				if(member_to->expression.subtract)
					values[MARSHAL_TIEP_ADD] += member_to->expression.values.integer[1];
			}
			if(values[MARSHAL_TIEP_FIRST_MULT] == values[MARSHAL_TIEP_SECOND_DIV] &&
				values[MARSHAL_TIEP_FIRST_DIV] == 1 &&
				values[MARSHAL_TIEP_ADD] == values[MARSHAL_TIEP_SUBTRACT] &&
				values[MARSHAL_TIEP_SECOND_MULT] == 1) // does the expression cancle it self out.
				return 0;
			if(values[MARSHAL_TIEP_ADD] > values[MARSHAL_TIEP_SUBTRACT])
			{
				values[MARSHAL_TIEP_ADD] -= values[MARSHAL_TIEP_SUBTRACT];
				values[MARSHAL_TIEP_SUBTRACT] = 0;
			}else
			{
				values[MARSHAL_TIEP_SUBTRACT] -= values[MARSHAL_TIEP_ADD];
				values[MARSHAL_TIEP_ADD] = 0;
			}

#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
			printf("\tOP MARSHAL_OP_CONVERT_EXPRESSION_INTEGER_MARSHAL_TO_MARSHAL\n");
#endif

			convesion_instruction = MARSHAL_OP_CONVERT_EXPRESSION_INTEGER_MARSHAL_TO_MARSHAL;
			if(from_is_layout)
				convesion_instruction += 1;
			if(to_is_layout)
				convesion_instruction += 2;
			*instructions++ = convesion_instruction;
			*instructions++ = convert;
			memcpy(instructions, &values, sizeof(uint64) * MARSHAL_TIEP_COUNT);
			return 2 + sizeof(uint64) * MARSHAL_TIEP_COUNT;
		}


		value_a = 1;
		value_b = 0;
		if(member_from->expression.type == MARSHAL_PCT_DOUBLE_COMPUTE)
		{
			if(member_from->expression.mult)
				value_a *= member_from->expression.values.real[0];
			if(member_from->expression.divide)
				value_a /= member_from->expression.values.real[0];
			if(member_from->expression.add)
				value_b += member_from->expression.values.real[1];
			if(member_from->expression.subtract)
				value_b -= member_from->expression.values.real[1];
		}
		if(member_from->expression.type == MARSHAL_PCT_INTEGER_COMPUTE)
		{
			if(member_from->expression.mult)
				value_a *= (double)member_from->expression.values.integer[0];
			if(member_from->expression.divide)
				value_a /= (double)member_from->expression.values.integer[0];
			if(member_from->expression.add)
				value_b += (double)member_from->expression.values.integer[1];
			if(member_from->expression.subtract)
				value_b -= (double)member_from->expression.values.integer[1];
		}
		if(member_to->expression.type == MARSHAL_PCT_DOUBLE_COMPUTE)
		{
			if(member_to->expression.mult)
				value_a /= member_to->expression.values.real[0];
			if(member_to->expression.divide)
				value_a *= member_to->expression.values.real[0];
			if(member_to->expression.add)
				value_b -= member_to->expression.values.real[1] / value_a;
			if(member_to->expression.subtract)
				value_b += member_to->expression.values.real[1] / value_a;
		}
		if(member_to->expression.type == MARSHAL_PCT_INTEGER_COMPUTE)
		{
			if(member_to->expression.mult)
				value_a /= (double)member_to->expression.values.integer[0];
			if(member_to->expression.divide)
				value_a *= (double)member_to->expression.values.integer[0];
			if(member_to->expression.add)
				value_b -= (double)member_to->expression.values.integer[1] / value_a;
			if(member_to->expression.subtract)
				value_b += (double)member_to->expression.values.integer[1] / value_a;
		}
		if(value_a == 1 && value_b == 0)
			return 0;


#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
		printf("\tOP MARSHAL_OP_CONVERT_EXPRESSION_DOUBLE_MARSHAL_TO_MARSHAL\n");
#endif
		convesion_instruction = MARSHAL_OP_CONVERT_EXPRESSION_DOUBLE_MARSHAL_TO_MARSHAL;
		if(from_is_layout)
			convesion_instruction += 1;
		if(to_is_layout)
			convesion_instruction += 2;
		*instructions++ = convesion_instruction;
		*instructions++ = convert;
		memcpy(instructions, &value_a, sizeof(double));
		instructions += sizeof(double);
		memcpy(instructions, &value_b, sizeof(double));
		return 2 + sizeof(double) + sizeof(double);
	}
	return 0;
}

uint8 *marshal_transform_compiler_transfer(uint8 *instructions, MarshalParserLayoutStructMember *member_from, MarshalParserLayoutStructMember *member_to, MarshalTypeID type_from, MarshalTypeID type_to, boolean both_indirected, boolean from_is_layout, boolean to_is_layout, MarshalHandleHeader *from, MarshalHandleHeader *to, MarshalTransformCompileToDo *to_do_list, uint32 *to_do_list_length)
{
	uint8 *from_buffer, *to_buffer;
	uint32 i, u32, convert = 0;
	double d;
	uint16 u16;
	if(MARSHAL_TYPE_IS_STRUCT(type_to))
	{
		u32 = type_from | (type_to << 16);
		for(i = 0; i < *to_do_list_length && to_do_list[i].types != u32; i++);
		if(i == *to_do_list_length)
		{
			to_do_list[i].types = u32;
			(*to_do_list_length)++;
		}
		if(!both_indirected)
		{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
			printf("\tOP MARSHAL_OP_CONVERT_STRUCT:\n");
#endif
			*instructions++ = (uint8)MARSHAL_OP_CONVERT_STRUCT;
			memcpy(instructions, &u32, sizeof(uint32));
			instructions += sizeof(uint32); //jump address;
		}
		return instructions;
	}
	if(type_to == MARSHAL_TYPE_TEXT)
	{
		if(type_from == MARSHAL_TYPE_TEXT)
		{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
			printf("\tOP MARSHAL_OP_MEMCPY_NULL_TERMINATED:\n");
#endif
			*instructions++ = MARSHAL_OP_MEMCPY_NULL_TERMINATED;
		}else if(MARSHAL_TYPE_IS_ENUM(type_from))
		{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
			printf("\tOP MARSHAL_OP_CONVERT_INTEGER_TO_SLOT:\n");
#endif
			*instructions++ = MARSHAL_OP_CONVERT_TEXT_TO_SLOT;
			u16 = type_to;
			memcpy(instructions, &u16, sizeof(uint16));
			instructions += sizeof(uint16);
			if(MARSHAL_TYPE_IS_ENUM_ORDERD(type_to) || !to_is_layout)
			{
				if(to_is_layout)
				{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
					printf("\tOP MARSHAL_OP_CONVERT_NUMBER_WITH_PARAM_MARSHAL_TO_MEMORY:\n");
#endif
					*instructions++ = MARSHAL_OP_CONVERT_NUMBER_WITH_PARAM_MARSHAL_TO_MEMORY;
					*instructions++ = (MARSHAL_TYPE_UINT8 << 4) | MARSHAL_TYPE_INT32;
				} else
				{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
					printf("\tOP MARSHAL_OP_MEMCPY_1X:\n");
#endif
					*instructions++ = MARSHAL_OP_MEMCPY_1X;
				}
			} else
			{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
				printf("\tOP MARSHAL_OP_CONVERT_UNORDERD_ENUM_TO_NUMBER_TO:\n");
#endif
				*instructions++ = MARSHAL_OP_CONVERT_UNORDERD_ENUM_TO_NUMBER_TO;
				*instructions++ = (type_to - MARSHAL_TYPE_CUSTOM_ID_START) >> 2;
				d = 1.0;
				memcpy(instructions, &d, sizeof(double));
				instructions += sizeof(double);
				d = 0.0;
				memcpy(instructions, &d, sizeof(double));
				instructions += sizeof(double);
			}
			return instructions;
		}else
		{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
			printf("\tOP MARSHAL_OP_CONVERT_TO_TEXT:\n");
#endif
			*instructions++ = MARSHAL_OP_CONVERT_TO_TEXT;
			u16 = 0;
			if(type_from != MARSHAL_TYPE_POINTER_NUMBER)
				u16 = type_from;
			memcpy(instructions, &u16, sizeof(uint16));
			instructions += sizeof(uint16);
		}
		return instructions;
	}

	if(MARSHAL_TYPE_IS_ENUM(type_from))
	{
		from_buffer = marshal_handle_parse_enum_find(from, type_from);


		if(MARSHAL_TYPE_IS_ENUM(type_to))
		{
			if(from_is_layout)
			{
				if(MARSHAL_TYPE_IS_ENUM_ORDERD(type_from))
				{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
					printf("\tOP MARSHAL_OP_CONVERT_INTEGER_TO_SLOT:\n");
#endif
					*instructions++ = MARSHAL_OP_CONVERT_INTEGER_TO_SLOT;
				}
				else
				{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
					printf("\tOP MARSHAL_OP_CONVERT_NUMBER_TO_SLOT_FROM:\n");
#endif
					*instructions++ = MARSHAL_OP_CONVERT_NUMBER_TO_SLOT_FROM;
					*instructions++ = (type_from - MARSHAL_TYPE_CUSTOM_ID_START) >> 2;
					d = 1.0;
					memcpy(instructions, &d, sizeof(double));
					instructions += sizeof(double);
					d = 0.0;
					memcpy(instructions, &d, sizeof(double));
					instructions += sizeof(double);
				}
			}

			to_buffer = marshal_handle_parse_enum_find(to, type_to);
			if(from_buffer != NULL && to_buffer != NULL)
			{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
				printf("\tOP MARSHAL_OP_CONVERT_ENUM_TO_ENUM:\n");
#endif
				*instructions++ = MARSHAL_OP_CONVERT_ENUM_TO_ENUM;
				*instructions = marshal_pack_enum_enum_conversion(&instructions[1], from_buffer, to_buffer);
				instructions += 1 + *instructions;
				if(to_is_layout)
				{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
					printf("\tOP MARSHAL_OP_CONVERT_UNORDERD_ENUM_TO_NUMBER_TO:\n");
#endif
					*instructions++ = MARSHAL_OP_CONVERT_UNORDERD_ENUM_TO_NUMBER_TO;
					*instructions++ = (type_to - MARSHAL_TYPE_CUSTOM_ID_START) >> 2;
					d = 1.0;
					memcpy(instructions, &d, sizeof(double));
					instructions += sizeof(double);
					d = 0.0;
					memcpy(instructions, &d, sizeof(double));
					instructions += sizeof(double);
				}else
				{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
					printf("\tOP MARSHAL_OP_MEMCPY_1X:\n");
#endif
					*instructions++ = MARSHAL_OP_MEMCPY_1X;
				}
				return instructions;
			}else
			{
				if(from_buffer == NULL)
					printf("Marshal Error: enum type %u does not exits\n", type_from);
				if(to_buffer == NULL)
					printf("Marshal Error: enum type %u does not exits\n", type_to);
				type_to = type_from = MARSHAL_TYPE_UINT8;
				from_is_layout = to_is_layout = FALSE;
			}
		}else if(!from_is_layout)
		{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
			printf("\tOP MARSHAL_OP_CONVERT_UNORDERD_ENUM_TO_NUMBER:\n");
#endif
			*instructions++ = MARSHAL_OP_CONVERT_UNORDERD_ENUM_TO_NUMBER_FROM;
			*instructions++ = (type_from - MARSHAL_TYPE_CUSTOM_ID_START) >> 2;
			if(type_to == MARSHAL_TYPE_POINTER_NUMBER)
				*instructions++ = 0;
			else
				*instructions++ = (type_to << 4);
			d = 1.0;
			memcpy(instructions, &d, sizeof(double));
			instructions += sizeof(double);
			d = 0.0;
			memcpy(instructions, &d, sizeof(double));
			instructions += sizeof(double);
			return instructions;
		}else if(MARSHAL_TYPE_IS_ENUM_ORDERD(type_from))
			type_from = (from_buffer[0] >> 3);
		else
			type_from = MARSHAL_TYPE_INT32;
	}else if(MARSHAL_TYPE_IS_ENUM(type_to))
	{
		if(MARSHAL_TYPE_IS_ENUM_ORDERD(type_to))
		{
			if(to_is_layout)
				type_from = MARSHAL_TYPE_INT32;
			else
				type_to = MARSHAL_TYPE_UINT8;
		}else
		{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
			printf("\tOP MARSHAL_OP_CONVERT_NUMBER_TO_SLOT_TO:\n");
#endif
			*instructions++ = MARSHAL_OP_CONVERT_NUMBER_TO_SLOT_TO;
			*instructions++ = (type_to - MARSHAL_TYPE_CUSTOM_ID_START) >> 2;
			*instructions++ = type_from;
			d = 1.0;
			memcpy(instructions, &d, sizeof(double));
			instructions += sizeof(double);
			d = 0.0;
			memcpy(instructions, &d, sizeof(double));
			instructions += sizeof(double);
			if(to_is_layout)
			{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
				printf("OP MARSHAL_OP_CONVERT_UNORDERD_ENUM_TO_NUMBER_TO:\n");
#endif
				*instructions++ = MARSHAL_OP_CONVERT_UNORDERD_ENUM_TO_NUMBER_TO;
				*instructions++ = (type_to - MARSHAL_TYPE_CUSTOM_ID_START) >> 2;
				d = 1.0;
				memcpy(instructions, &d, sizeof(double));
				instructions += sizeof(double);
				d = 0.0;
				memcpy(instructions, &d, sizeof(double));
				instructions += sizeof(double);
			}else
			{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
				printf("\tOP MARSHAL_OP_MEMCPY_1X:\n");
#endif
				*instructions++ = MARSHAL_OP_MEMCPY_1X;
			}
			return instructions;
		}
	}

	if(type_to < MARSHAL_TYPE_END_OF_NUMBERS)
		convert = (type_to << 4) | (1 << 16);
	if(type_from < MARSHAL_TYPE_END_OF_NUMBERS)
		convert |= type_from  | (1 << 16);

	i = marshal_transform_compiler_transfer_expression(instructions, member_from, member_to, convert, from_is_layout, to_is_layout);
	if(i != 0)
		return instructions + i;

	if(type_to == type_from && type_from < MARSHAL_TYPE_END_OF_NUMBERS
#ifndef MARSHAL_LITTLE_ENDIAN
		&& from_is_layout == to_is_layout
#endif
		)
	{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
		printf("\tOP MARSHAL_OP_MEMCPY_X:\n");
#endif
		*instructions++ = (uint8)(MARSHAL_OP_MEMCPY_1X + marshal_type_shift[type_from]);
		return instructions;
	}

	i = MARSHAL_OP_CONVERT_NUMBER_MARSHAL_TO_MARSHAL;
	if(from_is_layout)
		i += 1;
	if(to_is_layout)
		i += 2;

	if(convert)
	{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
		printf("\tOP MARSHAL_OP_CONVERT_NUMBER_WITH_PARAM:\n");
#endif
		*instructions++ = i + 4;
		*instructions++ = convert & 0xFF;
	}else
	{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
		printf("\tOP MARSHAL_OP_CONVERT_NUMBER:\n");
#endif
		*instructions++ = i;
	}
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
	printf("\tTRANSFER, Type %u to Type %u\n", type_from, type_to);
#endif

	return instructions;
}

size_t marshal_transform_compiler_struct(uint8 *instructions, size_t instruction_buffer_size, MarshalHandleHeader *from, boolean from_is_layout, MarshalTypeID from_id, MarshalHandleHeader *to, boolean to_is_layout, MarshalTypeID to_id, MarshalTransformCompileToDo *to_do_list, uint32 *to_do_list_length)
{
	MarshalParserLayoutStructHeader header_from, header_to;
	MarshalParserLayoutStructMember member_from, member_to, *member_from_pointer, *member_to_pointer, member_buffer[2];
	uint8 *struct_from, *struct_to, *match, *layout_from = NULL, *layout_to = NULL, *instruction_start, *union_start, *enum_data;
	size_t struct_from_size, struct_to_size, i, j, k, add, count, last_from_offset, last_to_offset, size_of_from, size_of_to;
	uint32 skips, type_to, vector_to, unit_to, type_from, vector_from, unit_from, member_id, vector, u32;
	uint32 length_from, length_to, length_limit, pointer_size_to = sizeof(MarshalTypeID), pointer_size_from = sizeof(MarshalTypeID);
	MarshalTypeID read_type, write_type;
	boolean is_union;
	char *name_to, *name_from, *c;
	void *default_value, *def;


	struct_from = marshal_handle_parse_struct_find(from, from_id);
	if(!from_is_layout)
		size_of_from = marshal_struct_unpack_sizeof(struct_from);
	add = MARSHAL_STRUCT_HEADER_SIZE(struct_from);
	struct_from_size = MARSHAL_PACK_STRUCT_SIZE_GET(struct_from) - add;


	struct_from += add;

	struct_to = marshal_handle_parse_struct_find(to, to_id);
	if(!to_is_layout)
		size_of_to = marshal_struct_unpack_sizeof(struct_to);
	add = MARSHAL_STRUCT_HEADER_SIZE(struct_to);
	struct_to_size = MARSHAL_PACK_STRUCT_SIZE_GET(struct_to) - add;
	struct_to += add;

	instruction_start = instructions;



	if(from_is_layout)
	{
		layout_from = marshal_parser_layout_type_find(from->memory_layout, from_id);
		layout_from = marshal_parser_layout_header_unpack(layout_from, &header_from);
		pointer_size_from = sizeof(void *);
		size_of_from = (size_t)header_from.size.values.integer[0];
	}

	if(to_is_layout)
	{
		layout_to = marshal_parser_layout_type_find(to->memory_layout, to_id);
		layout_to = marshal_parser_layout_header_unpack(layout_to, &header_to);
		pointer_size_to = sizeof(void *);
		size_of_to = (size_t)header_to.size.values.integer[0];
	}

	if(instruction_buffer_size < mararshal_transform_execute_instruction_size_table[MARSHAL_OP_START])
		return 0;
	*instructions++ = MARSHAL_OP_START;
	u32 = from_id | (to_id << 16);
	memcpy(instructions, &u32, sizeof(uint32));
	instructions += sizeof(uint32);
	instructions += sizeof(uint32); // holes for size
	memcpy(instructions, &size_of_from, sizeof(size_t));
	instructions += sizeof(size_t);
	memcpy(instructions, &size_of_to, sizeof(size_t));
	instructions += sizeof(size_t);

	if(to_is_layout && header_to.init_instructions != NULL)
	{
		add = marshal_transform_compiler_memory_size(header_to.init_instructions);
		if(instruction_buffer_size < (instructions - instruction_start) + 1 + add)
			return 0;
		*instructions++ = MARSHAL_OP_MEMSET_INIT;
		memcpy(instructions, header_to.init_instructions, add);
		instructions += add;
	}

	last_from_offset = 0;
	last_to_offset = 0;
	member_from.vector.type = MARSHAL_PCT_FIXED_INTEGER;
	member_from.expression.type = MARSHAL_PCT_FIXED_INTEGER;
	member_from.dimentions = 0;
	member_to.offset = 0;
	member_to.vector.type = MARSHAL_PCT_FIXED_INTEGER;
	member_to.expression.type = MARSHAL_PCT_FIXED_INTEGER;
	member_to.dimentions = 0;

	skips = 0;
	length_limit = 0;
	for(i = 0; i < struct_to_size; i += MARSHAL_STRUCT_MEMBER_SIZE(&struct_to[i]))
	{
		match = marshal_transform_compiler_match(struct_from, struct_from_size, &struct_to[i], &member_id, &member_from, &member_to);
		if(match != NULL)
		{

			if((!MARSHAL_TYPE_IS_STRUCT(member_from.type) || marshal_handle_parse_struct_find(from, member_from.type) != NULL) &&
				(!MARSHAL_TYPE_IS_STRUCT(member_to.type) || marshal_handle_parse_struct_find(to, member_to.type) != NULL))
			{
				if(to_is_layout)
				{
					layout_to = marshal_parser_layout_member_unpack(layout_to, &member_to, skips);
					skips = 0;
				}
				if(from_is_layout)
				{
					marshal_parser_layout_member_unpack(layout_from, &member_from, member_id);
					if(member_to.type == MARSHAL_TYPE_POINTER_NUMBER)
						member_to.type = member_from.type;
				}

				if(instruction_buffer_size < (instructions - instruction_start) + mararshal_transform_execute_instruction_size_table[MARSHAL_OP_FROM_OFFSET32]
																				+ mararshal_transform_execute_instruction_size_table[MARSHAL_OP_TO_OFFSET32])
					return 0;

				instructions = marshal_transform_offset(instructions, member_from.offset, member_to.offset, last_from_offset, last_to_offset);
				last_to_offset = member_to.offset;
				last_from_offset = member_from.offset;

#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
				printf("\t - Offset from %u to %u\n", (uint)member_from.offset, (uint)member_to.offset);
#endif
				union_start = instructions;
				is_union = (add = marshal_transform_union_count(from, &member_from, to, &member_to, from_is_layout, to_is_layout, instructions, &count)) > 0;
				instructions += add;			 

				for(j = 0; j < count; j++)
				{
					member_from_pointer = &member_from;
					member_to_pointer = &member_to;

					if(instruction_buffer_size < (instructions - instruction_start) + mararshal_transform_execute_instruction_size_table[MARSHAL_OP_MEMSET])
						return 0;

					

					instructions += marshal_transform_union_select(from, &member_from,
																	to, &member_to, 
																	i, 
																	&member_from_pointer, 
																	&member_to_pointer, 
																	from_is_layout, 
																	to_is_layout, 
																	member_buffer,
																	instructions,
																	union_start);


					if(member_to_pointer->type != ~0)
					{

						marshal_transform_compiler_select_type(from, member_from_pointer, to, member_to_pointer, from_is_layout, to_is_layout);
						length_from = marshal_transform_compiler_length(member_from_pointer, from_is_layout);
						length_to = marshal_transform_compiler_length(member_to_pointer, to_is_layout);

						if(instruction_buffer_size < (instructions - instruction_start) + mararshal_transform_execute_instruction_size_table[MARSHAL_OP_SIZE_LOOKUP_MULT_ADD])
							return 0;

						if(from_is_layout)
							instructions = marshal_transform_compiler_indirection_from_layout(instructions, member_from_pointer, &read_type);
						else
							instructions = marshal_transform_compiler_indirection_from_marshal(instructions, member_from_pointer, &read_type, from);

						write_type = member_to_pointer->type;


						if(instruction_buffer_size < (instructions - instruction_start) + mararshal_transform_execute_instruction_size_table[MARSHAL_OP_DIMENSION_SET])
							return 0;

						instructions = marshal_transform_compiler_size(instructions, length_from, length_to, read_type, write_type, &length_limit);

						if(instruction_buffer_size < (instructions - instruction_start) + mararshal_transform_execute_instruction_size_table[MARSHAL_OP_SIZE_WRITE_MULT_ADD]
																					+ mararshal_transform_execute_instruction_size_table[MARSHAL_OP_ALLOCATE_MARSHAL_STRUCT_DEFER])
							return 0;

						if(to_is_layout)
							instructions = marshal_transform_compiler_indirection_to_layout(instructions, member_to_pointer, &length_to, &write_type, read_type, member_from_pointer->indirection_count != 0, to);
						else
							instructions = marshal_transform_compiler_indirection_to_marshal(instructions, member_to_pointer, &length_to, &write_type, read_type, member_from_pointer->indirection_count != 0, to);


						if(instruction_buffer_size < (instructions - instruction_start) + mararshal_transform_execute_instruction_size_table[MARSHAL_OP_CONVERT_EXPRESSION_INTEGER_MARSHAL_TO_MARSHAL])
							return 0;
						
						instructions = marshal_transform_compiler_transfer(instructions, member_from_pointer, member_to_pointer, read_type, write_type, member_from_pointer->indirection_count != 0 && member_to_pointer->indirection_count != 0, from_is_layout, to_is_layout, from, to, to_do_list, to_do_list_length);

						if(!is_union)
						{
							if(member_from_pointer->indirection_count)
								last_from_offset += pointer_size_from;
							else if(MARSHAL_TYPE_IS_ENUM(read_type))
							{
								if(from_is_layout)
								{
									if((read_type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD)
									{
										enum_data = marshal_handle_parse_enum_find(from, read_type);
										last_from_offset += marshal_type_size[MARSHAL_PACK_ENUM_UNORDERD_VALUE_TYPE_GET(enum_data)];
									}else
										last_from_offset += sizeof(int);
								}else
									last_from_offset += 1;
							}else if(!MARSHAL_TYPE_IS_STRUCT(read_type))
							{
								if((MARSHAL_TYPE_TEXT == read_type || MARSHAL_TYPE_TEXT == write_type) && write_type != read_type)
									last_from_offset += length_from << marshal_type_shift[read_type];
								else
									last_from_offset += length_limit << marshal_type_shift[read_type];
							}
							if(member_to_pointer->indirection_count)
								last_to_offset += pointer_size_to;
							else if(MARSHAL_TYPE_IS_ENUM(write_type))
							{
								if(from_is_layout)
								{
									if((write_type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD)
									{
										enum_data = marshal_handle_parse_enum_find(from, write_type);
										last_to_offset += marshal_type_size[MARSHAL_PACK_ENUM_UNORDERD_VALUE_TYPE_GET(enum_data)];
									} else
										last_to_offset += sizeof(int);
								} else
									last_to_offset += 1;
							}
							else if(!MARSHAL_TYPE_IS_STRUCT(write_type))
								last_to_offset += length_limit << marshal_type_shift[write_type];
						}

						if(instruction_buffer_size < (instructions - instruction_start) + mararshal_transform_execute_instruction_size_table[MARSHAL_OP_DEBUG_OFFSET])
							return 0;

#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
						printf("\tOP MARSHAL_OP_DEBUG_OFFSET: from %u to %u\n", (uint)last_from_offset, (uint)last_to_offset);
						*instructions++ = MARSHAL_OP_DEBUG_OFFSET;
						memcpy(instructions, &last_from_offset, sizeof(size_t));
						instructions += sizeof(size_t);
						memcpy(instructions, &last_to_offset, sizeof(size_t));
						instructions += sizeof(size_t);
#endif
					}
				}
			}
		}else
			skips++;
		member_to.offset += MARSHAL_STRUCT_MEMBER_SIZE_OF(&struct_to[i]);
	}
	*instructions++ = MARSHAL_OP_END;
	u32 = instructions - instruction_start;
	memcpy(&instruction_start[1 + sizeof(uint32)], &u32, sizeof(uint32)); // write length of instructions. 
	return u32;
}

void marshal_transform_compiler_link(MarshalTransformCompileToDo *to_do_list, uint8 *instructions, uint8 *end)
{
	uint8 *start;
	uint32 types, u32 = 0, add;
	MarshalTransformCompileToDo *todo;
	start = instructions;
	instructions += MARSHAL_TRANSFORM_HEADER;
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
	printf("Marshal transform linking:\n");
	printf("-------------------------\n");
#endif
	while(instructions != end)
	{
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
		printf("  [%03u]instruction %u ", (uint)(instructions - start), (uint)*instructions);
#endif
		if(MARSHAL_OP_CONVERT_STRUCT == *instructions ||
			MARSHAL_OP_ALLOCATE_MEMORY_STRUCT_DEFER == *instructions ||
			MARSHAL_OP_ALLOCATE_MARSHAL_STRUCT_DEFER == *instructions)
		{
			memcpy(&types, &instructions[1], sizeof(uint32));
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
			printf(" linking to type -> type %u to %u", types & 0xFFFF, types >> 16);
#endif
			for(todo = to_do_list; todo->types != types; todo++);
			u32 = todo->position;
			if(MARSHAL_OP_ALLOCATE_MEMORY_STRUCT_DEFER == *instructions ||
				MARSHAL_OP_ALLOCATE_MARSHAL_STRUCT_DEFER == *instructions)
				u32 |= 1 << 31;
			memcpy(&instructions[1], &u32, sizeof(uint32));
		}
		if(*instructions < MARSHAL_OP_DYNAMIC_START)
			add = mararshal_transform_execute_instruction_size_table[*instructions];
		else if(*instructions == MARSHAL_OP_CONVERT_ENUM_TO_ENUM)
			add = instructions[1] + 2;
		else if(*instructions == MARSHAL_OP_MEMSET_INIT)
			add = 1 + marshal_transform_compiler_memory_size(&instructions[1]);
		else
		{
			printf("Marshal Error: Uncaught instruction\n");
			exit(0);
		}
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
		printf(" size %u\n", add);
#endif
		instructions += add;
	}
}

#define MARSHAL_TRANSFORM_STACK_INSTRUCTION_COUNT 4096

void *marshal_transform_create_internal(MarshalHandleHeader *from, MarshalHandleHeader *to, uint8 *stack_instruictions, boolean from_memory_layout, boolean to_memory_layout)
{
	uint8 *instructions, *end, *output, *op, *size_position;
	MarshalTransformCompileToDo to_do_list_buffer[256], *to_do_list;
	uint32 to_do_list_length, u32;
	size_t size_from, size_to, add, allocated = MARSHAL_TRANSFORM_STACK_INSTRUCTION_COUNT;
	uint i;
	if(from_memory_layout && from->memory_layout == NULL)
	{
		printf("Marshal Error: creating transform from memory using a handle that does not contain layout information.\n");
		return NULL;
	}
	if(to_memory_layout && to->memory_layout == NULL)
	{
		printf("Marshal Error: creating transform to memory using a handle that does not contain layout information.\n");
		return NULL;
	}

	if(NULL == marshal_handle_parse_struct_find(from, MARSHAL_TYPE_ROOT_STRUCT))
	{
		printf("Marshal Error: Failed to create transform because the source structure does not have a root.\n");
		return NULL;
	}
	if(NULL == marshal_handle_parse_struct_find(to, MARSHAL_TYPE_ROOT_STRUCT))
	{
		printf("Marshal Error: Failed to create transform because the destination structure does not have a root.\n");
		return NULL;
	}

	to_do_list = to_do_list_buffer;
	to_do_list[0].types = (64 << 16) | 64;
	to_do_list_length = 1;
	if(stack_instruictions == NULL)
		instructions = malloc(allocated);
	else
		instructions = stack_instruictions;
	if(instructions == NULL)
		return NULL;
	op = instructions + MARSHAL_TRANSFORM_HEADER;

#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
	printf("Marshal transform compiling:\n");
	printf("----------------------------\n");
#endif
	for(i = 0; i < to_do_list_length; i++)
	{
		to_do_list[i].position = op - instructions;
		while((add = marshal_transform_compiler_struct(op, allocated - to_do_list[i].position, from, from_memory_layout, to_do_list[i].types & ((1 << 16) - 1), to, to_memory_layout, (to_do_list[i].types >> 16) & ((1 << 16) - 1), to_do_list, &to_do_list_length)) == 0)
		{
			op = instructions;
			allocated <<= 2;
			if(instructions == stack_instruictions)
			{
				instructions = malloc(allocated);
				if(instructions == NULL)
					return NULL;
				memcpy(instructions, op, to_do_list[i].position);
				op = instructions + to_do_list[i].position;
			}else
			{
				instructions = realloc(op, allocated);
				if(instructions == NULL)
				{
					free(op);
					return NULL;
				}
				op = instructions + to_do_list[i].position;
			}
		}
		op += add;
	}
#ifdef MARSHAL_PRINT_COMPILATION_DEBUG
	printf("Compile complete: instruction count %u \n\n", op - instructions);
#endif
	marshal_transform_compiler_link(to_do_list, instructions, op);
	return instructions;
}

void *marshal_transform_create(MarshalHandleHeader *from, MarshalHandleHeader *to, boolean from_memory_layout, boolean to_memory_layout)
{
	uint8 *instructions;
	instructions =  marshal_transform_create_internal(from, to, NULL, from_memory_layout, to_memory_layout);
	if(instructions == NULL)
		return NULL;

	if(from->flags & MARSHAL_HF_INVALID_HEADER_SIGNATURE)
		marshal_handle_compute_header_signature(from);
	memcpy(instructions, from->header_signature.bytes, MARSHAL_HEADER_SIGNATURE_SIZE);
	if(to->flags & MARSHAL_HF_INVALID_HEADER_SIGNATURE)
		marshal_handle_compute_header_signature(to);
	memcpy(&instructions[MARSHAL_HEADER_SIGNATURE_SIZE], to->header_signature.bytes, MARSHAL_HEADER_SIGNATURE_SIZE);
	instructions[MARSHAL_HEADER_SIGNATURE_SIZE * 2] = !!from_memory_layout | ((!!to_memory_layout) << 1);
	return instructions;
}

MarshalHandleHeader *marshal_transform_memory_to_marshal(char *layout, void *input_memory)
{
	uint8 instruction_buffer[MARSHAL_TRANSFORM_STACK_INSTRUCTION_COUNT], *ops;
	MarshalHandleHeader	*h;
	boolean transfer;
	h = marshal_parser_from_c_code(layout, 0, TRUE);
	marshal_print(h, NULL, FALSE);
	if(h != NULL)
	{
		ops = marshal_transform_create_internal(h, h, instruction_buffer, TRUE, FALSE);
		if(ops != NULL)
		{
			transfer = marshal_transform_internal(ops, h, h, input_memory, NULL);
			if(ops != instruction_buffer)
				free(ops);
			if(transfer)
				return h;
		}
		marshal_handle_free(h);
	}
	return NULL;
}

boolean marshal_transform_marshal_to_memory(MarshalHandleHeader *from, char *output_layout, void *output_memory)
{
	uint8 instruction_buffer[MARSHAL_TRANSFORM_STACK_INSTRUCTION_COUNT], *ops;
	MarshalHandleHeader	*to;
	boolean transfer = FALSE;
	to = marshal_parser_from_c_code(output_layout, 0, TRUE);
	if(to != NULL)
	{
		ops = marshal_transform_create_internal(from, to, instruction_buffer, FALSE, TRUE);
		if(ops != NULL)
		{
			transfer = marshal_transform_internal(ops, from, to, NULL, output_memory);
			if(ops != instruction_buffer)
				free(ops);
		}
		marshal_handle_free(to);
	}
	return transfer;
}


void marshal_transform_destroy(MarshalInstructionCache *cache)
{
	free(cache);
}