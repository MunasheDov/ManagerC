
#include <string.h>
#include "forge.h"
#define MARSHAL_INTERNAL
#include "marshal.h"


void marshal_parser_comment_copy(char *comment_buffer, char *comment)
{
	uint i;
	if(comment != NULL)
	{
		if(comment[1] == '*')
		{
			for(comment += 2; *comment <= ' '; comment++);
			for(i = 0; i < MARSHAL_MEMBER_COMMENT_SIZE_MAX - 1 && comment[i] != 0 && (comment[i] != '*' || comment[i + 1] != '/'); i++)
				comment_buffer[i] = comment[i];
			while(i > 0 && comment_buffer[i - 1] <= ' ')
				i--;
			comment_buffer[i] = 0;

		}else
		{
			for(comment += 2; *comment <= ' '; comment++);
			for(i = 0; i < MARSHAL_MEMBER_COMMENT_SIZE_MAX - 1 && comment[i] != 0 && comment[i + 1] != '\n'; i++)
				comment_buffer[i] = comment[i];
			while(i > 0 && comment_buffer[i - 1] <= ' ')
				i--;
			comment_buffer[i] = 0;
		}
	}
}


size_t marshal_parser_default(MarshalParserMember *member, MarshalParserType *types, uint *type_count, uint8 default_buffer[MARSHAL_MEMBER_DEFAULT_VALUE_SIZE_MAX])
{
	MarshalConvertParam param;
	void (*func)(uint8 *read, uint8 *write, MarshalConvertParam *param);
	size_t default_size_of, byte_size;
	int64 integer_value;
	double double_value;
	boolean written;
	char *n, *n2;
	uint8 *b, *end;
	void *read;
	uint i;
	if(member->indirection_expressions != NULL)
		return 0;
	default_size_of = member->vector.value;
	default_size_of <<= marshal_type_shift[member->type];
	if(member->type == MARSHAL_TYPE_TEXT)
	{

		memset(default_buffer, 0, MARSHAL_MEMBER_DEFAULT_VALUE_SIZE_MAX);
		n = member->default_value;
		if(*n == '\"')
		{
			for(i = 1; i < default_size_of && (n[i] != '\"' || n[i - 1] == '\\'); i++);
			memcpy(default_buffer, &n[1], i - 1);
			return i;			
		}
		return 0;
	}else
	{
		memset(default_buffer, 0, (member->vector.value << marshal_type_shift[member->type]));
		if(member->type >= MARSHAL_TYPE_REAL16 && member->type <= MARSHAL_TYPE_REAL64)
		{
			func = marshal_convert_func_simple_get(NULL, MARSHAL_TYPE_REAL64, 1, member->type, 1, &param);
			read = &double_value;
		}else
		{
			func = marshal_convert_func_simple_get(NULL, MARSHAL_TYPE_INT64, 1, member->type, 1, &param);
			read = &integer_value;
		}			
		n = member->default_value;
		MARSHAL_SKIP_WHITE_SPACE(n);
		if(*n == '{')
		{
			n++;
			MARSHAL_SKIP_WHITE_SPACE(n);
		}
		
		b = default_buffer;
		end = b + (member->vector.value << marshal_type_shift[member->type]);
		byte_size = marshal_type_size[member->type];
		for(; b < end, *n != '\0' && *n != '}' && *n != ';'; n = n2)
		{
			if(*n > ' ' && *n != ',' && *n != ';')
			{
				n2 = n;
				if(!marshal_expression_parser_const(n, types, *type_count, &integer_value, &double_value, member->type < MARSHAL_TYPE_BOUND_UINT8 || member->type > MARSHAL_TYPE_REAL64))
					break;
				while(*n2 != '\0' && *n2 != ',' && *n2 != ',' && *n2 != '}' && *n2 != ';')
					n2++;
				func(read, b, &param);
				b += byte_size;
			}
			else
				n2 = n + 1;
		}
		return (member->vector.value << marshal_type_shift[member->type]);
	}
}

boolean  marshal_parser_create_marshal_union(MarshalParserMember *member, MarshalParseBuffers *buffers)
{
	MarshalParserType *types;
	MarshalTypeID type, type_array[256];
	char name_buffer[MARSHAL_LIMIT_NAME_SIZE_MAX];
	uint i, j, members_found, name_length;
	size_t size_of;

	members_found = 0;
	for(i = 1; i < member->member_count; i++)
	{
		type = member[i].type;
		if(member[i].type != ~0)
		{
			if(type < MARSHAL_TYPE_END_OF_NUMBERS)	
				type = MARSHAL_TYPE_POINTER_NUMBER;
			else if(type == MARSHAL_TYPE_TEXT)	
				type = MARSHAL_TYPE_POINTER_TEXT;
			if(MARSHAL_TYPE_IS_POINTER(type))
			{
				for(j = 0; j < members_found && type_array[j] != type; j++);
				if(j == members_found)
					type_array[members_found++] = type;
			}
		}	
	}
	name_length = marshal_parser_copy_name(name_buffer, member->name);
	if(members_found == 0)
	{
		printf("Marashal Error: No vald members of Union %s\n", name_buffer);
		return FALSE;
	}
	if(members_found > 1 || buffers->layout_buffer != NULL)
	{
		size_of = marshal_pack_union_pack(&buffers->pack_buffer[buffers->pack_buffer_used], member->type, name_buffer, members_found, type_array);
		buffers->pack_buffer_used += size_of;
		buffers->types_used[MARSHAL_BT_UNION] += size_of;
	}else
		member->type = type_array[0];
	types = &buffers->types[buffers->type_count++];
	types->shared.member.size_and_offset = 0;
	types->shared.member.type_id = member->type;
	types->name = member->name;
	types->name_length = name_length;
	types->block_type = MARSHAL_BT_UNION;
	return TRUE;
}



uint marshal_parser_create_marshal_enum(char *name, uint enum_count, char *enum_names[256], MarshalEnumValueBuffer *enum_values, MarshalTypeID value_type, MarshalParseBuffers *buffers)
{
	char name_buffer[MARSHAL_LIMIT_NAME_SIZE_MAX];
	size_t size_of = 0;
	uint i, j, block, name_length;
	MarshalTypeID type_id;
	MarshalParserType *types;
	name_length = marshal_parser_copy_name(name_buffer, name);
	if(value_type >= MARSHAL_TYPE_END_OF_NUMBERS)
	{
		block = MARSHAL_BT_ENUM_ORDERD;
		enum_values = NULL;
		value_type = ~0;
		type_id = buffers->ids[MARSHAL_BT_ENUM_ORDERD];
	}else
	{
		block = MARSHAL_BT_ENUM_UNORDERD;
		type_id = buffers->ids[MARSHAL_BT_ENUM_ORDERD] + MARSHAL_BT_ENUM_UNORDERD - MARSHAL_BT_ENUM_ORDERD;
	}
	buffers->ids[MARSHAL_BT_ENUM_ORDERD] -= MARSHAL_TYPE_CUSTOM_ID_GAP;
	size_of = marshal_pack_enum_pack(&buffers->pack_buffer[buffers->pack_buffer_used], type_id, name_buffer, enum_count, value_type, enum_values, enum_names, FALSE);
	buffers->pack_buffer_used += size_of;
	buffers->types_used[block] += size_of;
	types = &buffers->types[buffers->type_count++];
	types->block_type = block;
	types->shared.member.type_id = type_id;
	types->name = name;
	types->name_length = name_length;
	return type_id;
}


void marshal_parser_create_marshal_struct(MarshalParserMember *member, MarshalParseBuffers *buffers)
{
	char comment_buffer[MARSHAL_MEMBER_COMMENT_SIZE_MAX], *c;
	char name_buffer[MARSHAL_LIMIT_NAME_SIZE_MAX], *count_post_fix = "count";
	MarshalMemoryLayout layout;
	MarshalParserType *parser_type;
	MarshalTypeID type_id;
	uint8 *buffer, *default_pointer, default_buffer[MARSHAL_MEMBER_DEFAULT_VALUE_SIZE_MAX];
	size_t size_of = 0, default_size_of, size, offset, add, alignment;
	int64 vector;
	double double_value;
	int64 value;
	uint i, j, k, l, name_length;

	if(member->comment != NULL)
	{
		marshal_parser_comment_copy(comment_buffer, member->comment);
		member->comment = comment_buffer;
//		printf(" /*%s*/", comment);
	}
//	printf("\n");
//	n = member->name;
	name_length = marshal_parser_copy_name(name_buffer, member->name);


	buffer = &buffers->pack_buffer[buffers->pack_buffer_used];
	size_of = marshal_struct_pack(buffer, member->type, name_buffer, member->comment, 0);
	member->comment = NULL;

	for(i = 1; i < member->member_count; i += member[i].member_count)
	{
		if(member[i].included == MARSHAL_PMI_INCLUDE)
		{
			c = NULL;
			if(member[i].comment != NULL)
			{
				marshal_parser_comment_copy(comment_buffer, member[i].comment);
				c = comment_buffer;
			}
			marshal_parser_copy_name(name_buffer, member[i].name);

			type_id = member[i].type;
			vector = member[i].vector.value;
			if(member[i].indirection_expressions != NULL && type_id < MARSHAL_TYPE_END_OF_NUMBERS)
				type_id = MARSHAL_TYPE_POINTER_NUMBER;
			if(member[i].indirection_expressions != NULL && type_id == MARSHAL_TYPE_TEXT)
				type_id = MARSHAL_TYPE_POINTER_TEXT;
			if(member[i].indirection_expressions != NULL || MARSHAL_TYPE_IS_POINTER(type_id) || MARSHAL_TYPE_IS_ENUM(type_id))
				vector = 1;
			default_pointer = NULL;
			if(member[i].default_value != NULL)
				if(0 != marshal_parser_default(&member[i], buffers->types, &buffers->type_count, default_buffer))
					default_pointer = default_buffer;
			size_of += marshal_member_pack(&buffer[size_of], type_id, vector, name_buffer, member[i].unit, NULL, default_pointer, c);
		}	
	}
	marshal_struct_pack_size(buffer, size_of);
	buffers->pack_buffer_used += size_of;
	buffers->types_used[MARSHAL_BT_STRUCT] += size_of;
	parser_type = &buffers->types[buffers->type_count++];
	parser_type->shared.member.size_and_offset = size_of;
	parser_type->shared.member.type_id = member->type;
	parser_type->name = member->name;
	parser_type->name_length = name_length;
	parser_type->block_type = MARSHAL_BT_STRUCT;
}
