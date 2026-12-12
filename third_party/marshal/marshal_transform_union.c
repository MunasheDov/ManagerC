
#include <string.h>
#include "forge.h"
#include "marshal.h"
#include "marshal_transform_internal.h"


uint8  marshal_number_type_conversion_score_table[] = {60, 54, 53, 52, 40, 34, 33, 32, 30, 24, 23, 22, 44, 43, 42, 20,
														49, 60, 54, 53, 29, 40, 34, 33, 19, 30, 24, 23, 50, 44, 43, 9,
														48, 49, 60, 54, 28, 29, 40, 34, 18, 19, 30, 24, 39, 50, 44, 8,
														47, 48, 49, 60, 27, 28, 29, 40, 17, 18, 19, 30, 38, 39, 50, 7,
														59, 53, 52, 51, 60, 54, 53, 52, 30, 24, 23, 22, 34, 33, 32, 20,
														48, 59, 53, 52, 49, 60, 54, 53, 19, 30, 24, 23, 40, 34, 33, 9,
														47, 48, 59, 53, 48, 49, 60, 54, 18, 19, 30, 24, 29, 40, 34, 8,
														46, 47, 48, 59, 47, 48, 49, 60, 17, 18, 19, 30, 28, 29, 40, 7,
														30, 24, 23, 22, 40, 34, 33, 32, 60, 54, 53, 52, 44, 43, 42, 20,
														19, 30, 24, 23, 29, 40, 34, 33, 49, 60, 54, 53, 50, 44, 43, 9,
														18, 19, 30, 24, 28, 29, 40, 34, 48, 49, 60, 54, 39, 50, 44, 8,
														17, 18, 19, 30, 27, 28, 29, 40, 47, 48, 49, 60, 38, 39, 50, 7,
														39, 50, 44, 43, 19, 30, 24, 23, 29, 40, 34, 33, 60, 54, 53, 9,
														38, 39, 50, 44, 18, 19, 30, 24, 28, 29, 40, 34, 49, 60, 54, 8,
														37, 38, 39, 50, 17, 18, 19, 30, 27, 28, 29, 40, 48, 49, 60, 7,
														40, 34, 33, 32, 50, 44, 43, 42, 30, 24, 23, 22, 14, 13, 12, 60};




/*
MARSHAL_TYPE_INT16 = 1,
MARSHAL_TYPE_INT32 = 2,
MARSHAL_TYPE_INT64 = 3,
MARSHAL_TYPE_UINT8 = 4,
MARSHAL_TYPE_UINT16 = 5,
MARSHAL_TYPE_UINT32 = 6,
MARSHAL_TYPE_UINT64 = 7,
MARSHAL_TYPE_BOUND_UINT8 = 8,
MARSHAL_TYPE_BOUND_UINT16 = 9,
MARSHAL_TYPE_BOUND_UINT32 = 10,
MARSHAL_TYPE_BOUND_UINT64 = 11,
MARSHAL_TYPE_REAL16 = 12,
MARSHAL_TYPE_REAL32 = 13,
MARSHAL_TYPE_REAL64 = 14,
MARSHAL_TYPE_BOOLEAN = 15,
*/

uint marshal_transform_union_score(MarshalHandleHeader *from,
									MarshalHandleHeader *to,
									MarshalTypeID type_from,
									MarshalTypeID type_to)
{
	uint8 *data_from, *data_to;
	uint i;
	if(type_from < MARSHAL_TYPE_END_OF_NUMBERS)
	{
		if(type_to < MARSHAL_TYPE_END_OF_NUMBERS)
			return 100 + marshal_number_type_conversion_score_table[type_from * MARSHAL_TYPE_END_OF_NUMBERS + type_to];
		if(type_to == MARSHAL_TYPE_POINTER_NUMBER)
			return 52;
		if(type_to == MARSHAL_TYPE_TEXT)
			return 51;
		if(type_to == MARSHAL_TYPE_POINTER_TEXT)
			return 50;
		return 0;
	}
	if(type_from == MARSHAL_TYPE_POINTER_TEXT)
	{
		if(type_to == MARSHAL_TYPE_POINTER_TEXT)
			return 101;
		if(type_to == MARSHAL_TYPE_TEXT)
			return 100;
		return 0;
	}
	if(type_from == MARSHAL_TYPE_TEXT)
	{
		if(type_to == MARSHAL_TYPE_TEXT)
			return 101;
		if(type_to == MARSHAL_TYPE_POINTER_TEXT)
			return 100;
		return 0;
	}
	if(type_from == MARSHAL_TYPE_ID)
	{
		if(type_to == MARSHAL_TYPE_ID)
			return 100;
		return 0;
	}
	if(MARSHAL_TYPE_IS_STRUCT(type_from))
	{
		if(MARSHAL_TYPE_IS_STRUCT(type_to))
		{
			if((data_from = marshal_handle_parse_struct_find(from, type_from)) != NULL)
			{
				if((data_to = marshal_handle_parse_struct_find(to, type_to)) != NULL)
				{
					return marshal_struct_compatibility_score(data_from, data_to);
				}
			}
		}
		return 0;
	}
}


uint marshal_transform_compiler_match_type_category(MarshalTypeID type)
{
	if(type <= MARSHAL_TYPE_INT64)
		return 0;
	if(type <= MARSHAL_TYPE_UINT64)
		return 1;
	if(type <= MARSHAL_TYPE_BOUND_UINT64)
		return 2;
	if(type <= MARSHAL_TYPE_REAL64)
		return 3;
	return 4;
}

void marshal_transform_compiler_match_type_table_gen()
{
	uint class_order[5 * 5] = {50, 30, 20, 40, 10, // signed integers
								49, 50, 20, 30, 10,  // unigned integers
								20, 30, 50, 40, 10,  // bound integers
								40, 20, 30, 50, 10, // floating point;
								30, 40, 20, 10, 50}; // boolean;
	uint i, j, category_from, category_to, score, found;
	printf("uint8  marshal_number_type_conversion_score_table[] = {");
	for(i = 0; i < MARSHAL_TYPE_BOOLEAN + 1; i++)
	{
		category_from = marshal_transform_compiler_match_type_category(i);
		found = 0;
		for(j = 0; j < MARSHAL_TYPE_BOOLEAN + 1; j++)
		{
			category_to = marshal_transform_compiler_match_type_category(j);
			score = class_order[category_from * 5 + category_to];
			if(marshal_type_shift[i] == marshal_type_shift[j])
			{
				score += 10;
			} else if(marshal_type_shift[i] < marshal_type_shift[j])
			{
				score += 5;
				score -= marshal_type_shift[j];
				score += marshal_type_shift[i];
			} else
			{
				score += marshal_type_shift[j];
				score -= marshal_type_shift[i];
			}
			if(i < MARSHAL_TYPE_BOOLEAN || j < MARSHAL_TYPE_BOOLEAN)
				printf("%u, ", score);
			else
				printf("%u};", score);
		}
		printf("\n\t\t\t\t\t\t\t");
	}
}


uint marshal_transform_union_count(MarshalHandleHeader *from,
									MarshalParserLayoutStructMember *member_from,
									MarshalHandleHeader *to,
									MarshalParserLayoutStructMember *member_to, 
									boolean from_is_layout,
									boolean to_is_layout,
									uint8 *instructions,
									size_t *count)
{
	MarshalParserLayoutStructHeader header_from, header_to;
	MarshalParserLayoutStructMember sub_member_from;
	MarshalUnionMembersHandle member_handle_from, member_handle_to = NULL;
	uint i, j, member_count_from, member_count_to, member_count;
	uint8 *layout_from, *instructions_start;
	instructions_start = instructions;
	*count = 1;
	if(member_from->type == MARSHAL_TYPE_POINTER_NUMBER)
	{
		if(MARSHAL_TYPE_IS_UNION(member_from->type))
		{
			*instructions = MARSHAL_OP_UNION_SELECT_MARSHAL;
			
		}
		return 0;
	}

	if(MARSHAL_TYPE_IS_UNION(member_from->type))
	{
		if(from_is_layout)
		{
		/*	layout_from = marshal_parser_layout_type_find(from->memory_layout, member_from->type);
			layout_from = marshal_parser_layout_header_unpack(layout_from, &sub_member_from);
			*instructions++ = MARSHAL_OP_UNION_SELECT_MEMORY_INSIDE;
			*instructions++ = sub_member_from.identifier_compute.type;
			memcpy(instructions, sub_member_from.member_identifier_id, sizeof(int32));
			instructions += sizeof(int32);*/
		}else
			*instructions++ = MARSHAL_OP_UNION_SELECT_MARSHAL;

		marshal_union_get(from, member_from->type, NULL, &member_count);
		*count = (size_t)member_count;
		instructions += *count * sizeof(uint32);
		return instructions - instructions_start;
	}
	return 0;
}

uint  marshal_transform_union_select(MarshalHandleHeader *from,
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
								uint8 *instruction_union_start)
{
	MarshalParserLayoutStructHeader header_from, header_to;
	MarshalParserLayoutStructMember sub_member;
	MarshalUnionMembersHandle member_handle = NULL;
	uint8 *instruction_start;
	MarshalTypeID type;
	uint8 *layout;
	int32 offset;
	uint i, next, count, found = ~0, best = 1, score;
	instruction_start = instruction;
	if(MARSHAL_TYPE_IS_UNION(member_from->type))
	{
		if(from_is_layout)
		{
			layout = marshal_parser_layout_type_find(from->memory_layout, member_from->type);
			layout = marshal_parser_layout_header_unpack(layout, &header_from);
			marshal_parser_layout_member_unpack(layout, member_buffer, loop);
			member_from = member_buffer;
			*member_from_pointer = member_buffer;
		}else
		{
			member_handle = marshal_union_get(from, member_from->type, NULL, &count);
			marshal_union_get_members(member_handle, loop, 1, &member_buffer->type);
			member_buffer->vector.values.integer[0] = 1;
			member_buffer->indirection_count = 0;
			member_buffer->dimentions = 0;
			member_from = member_buffer;
			*member_from_pointer = member_buffer;
		}
	}else
		*member_from_pointer = member_from;

	if(MARSHAL_TYPE_IS_UNION(member_to->type))
	{

		if(to_is_layout)
		{
			layout = marshal_parser_layout_type_find(to->memory_layout, member_to->type);
			layout = marshal_parser_layout_header_unpack(layout, &header_to);
			for(i = 0; i < header_to.structure_size; i = next)
			{
				next = marshal_parser_layout_member_unpack(&layout[i], &member_buffer[1], 0) - layout;
				score = marshal_transform_union_score(from, to, member_from->type, member_buffer[1].type);
				if(score > best)
				{
					best = score;
					found = i;
				}
				printf("type %u score %u\n", member_buffer[1].type, score);
			}
			if(found != ~0)
			{
				marshal_parser_layout_member_unpack(&layout[found], &member_buffer[1], 0);
				if(member_to->identifyer_outside.type == MARSHAL_PCT_MEMBER_DEPENDENT)
				{
					*instruction++ = MARSHAL_OP_MEMSET;
					*instruction++ = marshal_type_size[member_to->identifyer_outside.read_type];
					offset = member_to->identifyer_outside.read_offset;
					memcpy(instruction, &offset, sizeof(offset));
					instruction += sizeof(int32);
					marshal_generated_conversion((uint8 *) & member_buffer[1].member_identifier_id, instruction, (uint8)((MARSHAL_TYPE_INT64 << 4) | member_to->identifyer_outside.read_type), 1);
					instruction += sizeof(int64);
				}
			}else
				member_buffer[1].type = ~0; // Fail!!!
		}else
		{
			member_handle = marshal_union_get(to, member_to->type, NULL, &count);
			for(i = 0; i < count; i++)
			{
				marshal_union_get_members(member_handle, i, 1, &type);
				score = marshal_transform_union_score(from, to, member_from->type, type);
				if(score > best)
				{
					best = score;
					found = i;
				}
			}
			if(best > 1)
			{
				member_handle = marshal_union_get(to, member_to->type, NULL, &count);
				marshal_union_get_members(member_handle, found, 1, &member_buffer[1].type);
				member_buffer[1].vector.values.integer[0] = 1;
				member_buffer[1].indirection_count = MARSHAL_TYPE_IS_POINTER(member_buffer[1].type);
				member_buffer[1].expression.type = 0;
				member_buffer[1].dimentions = 0;
			}else
				member_buffer[1].type = ~0; // Fail!!!
		}
		
		member_to = &member_buffer[1];
		*member_to_pointer = member_to;

	}
	return instruction - instruction_start;
}