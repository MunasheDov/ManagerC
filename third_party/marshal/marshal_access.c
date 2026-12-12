
#include <string.h>
#include "forge.h"
#define MARSHAL_INTERNAL
#include "marshal.h"

#ifdef DEPRECATED

/* create member */

typedef struct{
	char *member_name;
	MarshalTypeID struct_id;
	char *struct_name;
	uint32 type;
	uint32 vector;
	uint32 unit;
	uint struct_counter;
	uint found_struct;
	char *comment;
	uint8 *data;
	uint8 enum_order; 
	int64 enum_unorderd;
	uint32 id;
	size_t struct_size;
	size_t offset;
	size_t content_size;
	boolean indirection;
}MarshalMemberCreateParam;


size_t marshal_member_write_func(uint8 *buffer, uint8 *prev_buffer, void *user)
{
	size_t output;
	output = marshal_member_pack_old(buffer, 
							   ((MarshalMemberCreateParam *)user)->type, 
							   ((MarshalMemberCreateParam *)user)->indirection, 
							   ((MarshalMemberCreateParam *)user)->vector, 
							   ((MarshalMemberCreateParam *)user)->member_name, 
							   ((MarshalMemberCreateParam *)user)->unit, 
							   ((MarshalMemberCreateParam *)user)->comment);
	if(((MarshalMemberCreateParam *)user)->indirection)
		((MarshalMemberCreateParam *)user)->type = MARSHAL_TYPE_UINT32;
	else if(((MarshalMemberCreateParam *)user)->type >= MARSHAL_TYPE_CUSTOM_ID_START)
		((MarshalMemberCreateParam *)user)->type = MARSHAL_TYPE_UINT8;
	return output;

}

/* new member add implementation */



MarshalParseFuncCommand marshal_member_count_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	char *member_name, *s;
	uint i;
	((MarshalMemberCreateParam *)user)->struct_size += marshal_member_sizeof(buffer);
	return MARSHAL_PFC_KEEP_GOING;
}

MarshalParseFuncCommand marshal_member_count_find_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	char *member_name, *s;
	uint i;
	member_name = marshal_member_name_old(buffer);
	s = ((MarshalMemberCreateParam *)user)->member_name;
	for(i = 0; member_name[i] == s[i] && s[i] != 0; i++);
	if(member_name[i] == s[i])
	{		
		((MarshalMemberCreateParam *)user)->indirection = marshal_member_indirection(buffer);
		((MarshalMemberCreateParam *)user)->type = marshal_member_storage_type(buffer);
		((MarshalMemberCreateParam *)user)->vector = marshal_member_vector(buffer);
		((MarshalMemberCreateParam *)user)->unit = marshal_member_unit_type(buffer);
		((MarshalMemberCreateParam *)user)->offset = ((MarshalMemberCreateParam *)user)->struct_size;
		if(((MarshalMemberCreateParam *)user)->indirection)
			return MARSHAL_PFC_DONE;
		params->test_func[MARSHAL_BTO_STRUCT_MEMBER] = marshal_member_count_func;
	}
	((MarshalMemberCreateParam *)user)->struct_size += marshal_member_sizeof(buffer);
	return MARSHAL_PFC_KEEP_GOING;
}


MarshalParseFuncCommand marshal_struct_end_parse_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	uint i;
	for(i = 0; i < MARSHAL_BTO_END_OF_RECORD + 1; i++)
		params->test_func[i] = NULL;
	*new_size = MARSHAL_MEMBER_MAX_HEADER_SIZE;
	return MARSHAL_PFC_INSERT_BEFORE;
}

MarshalParseFuncCommand marshal_struct_end_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	return MARSHAL_PFC_DONE;
}



MarshalParseFuncCommand marshal_struct_find_named_parse_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	uint i;
	if(((MarshalMemberCreateParam *)user)->found_struct == ((MarshalMemberCreateParam *)user)->struct_id)
	{
		for(i = 0; i < MARSHAL_BTO_END_OF_RECORD + 1; i++)
			params->test_func[i] = marshal_struct_end_parse_func;
		if(((MarshalMemberCreateParam *)user)->member_name == NULL)
			params->test_func[MARSHAL_BTO_STRUCT_MEMBER] = marshal_member_count_func;
		else
			params->test_func[MARSHAL_BTO_STRUCT_MEMBER] = marshal_member_count_find_func;
	}else
		((MarshalMemberCreateParam *)user)->found_struct += MARSHAL_TYPE_CUSTOM_ID_GAP;
	return MARSHAL_PFC_KEEP_GOING;
}

MarshalParseFuncCommand marshal_member_allocation_insert(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	uint type;
	type = marshal_allocation_type(buffer);
	if(((MarshalMemberCreateParam *)user)->found_struct == type)
	{
		size = marshal_allocation_content_sizeof(buffer);
		if(size == 0 || ((MarshalMemberCreateParam *)user)->struct_size == 0)
			size = 1;
		else
			size /= ((MarshalMemberCreateParam *)user)->struct_size;
		*new_size = MARSHAL_PACK_ALLOCATION_HEADER_SIZE + (marshal_type_size[((MarshalMemberCreateParam *)user)->type] * ((MarshalMemberCreateParam *)user)->vector + ((MarshalMemberCreateParam *)user)->struct_size) * size; 
		return MARSHAL_PFC_EXTEND;
	}
	return MARSHAL_PFC_KEEP_GOING;
}



extern MarshalTypeID marshal_allocation_type(uint8 *buffer);
extern size_t marshal_allocation_content_sizeof(uint8 *buffer);
extern uint8 *marshal_allocation_content(uint8 *buffer);
extern size_t marshal_allocation_size(uint8 *buffer, size_t content_size);
extern uint32 marshal_allocation_allocation_id(uint8 *buffer);
extern uint8 *marshal_allocation_write(uint8 *buffer, size_t content_size, uint type, uint32 allocation_id);


size_t marshal_member_insert_write_func(uint8 *buffer, uint8 *prev_buffer,  void *user)
{
	size_t array, i, j, new_size, old_size, data_size;
	uint32 allocation_id;	
	uint8 *write_buffer;
	allocation_id = marshal_allocation_allocation_id(prev_buffer);
	array = marshal_allocation_content_sizeof(prev_buffer);
	old_size = ((MarshalMemberCreateParam *)user)->struct_size;
	data_size = marshal_type_size[((MarshalMemberCreateParam *)user)->type] * ((MarshalMemberCreateParam *)user)->vector;
	new_size = old_size + data_size;
	if(array == 0 || old_size == 0)
		array = 1;
	else
		array /= old_size;

	write_buffer = marshal_allocation_write(buffer, new_size * array, 
									 ((MarshalMemberCreateParam *)user)->found_struct, 
									 allocation_id);

	i = marshal_block_size(buffer);
	if(MARSHAL_PACK_ALLOCATION_HEADER_SIZE + array * new_size != i)
		i = 0;

	if(((MarshalMemberCreateParam *)user)->found_struct != marshal_allocation_type(buffer))
		i = 0;

	if(prev_buffer == buffer)
	{
		for(i = array - 1; i != 0; i--)
		{		
			for(j = old_size; j != 0;)
			{
				j++;
				write_buffer[i * new_size + j] = buffer[i * old_size + j];
			}
		}
	}else
	{
		for(i = 0; i < array; i++)
			memcpy(&write_buffer[i * new_size], &prev_buffer[i * old_size], old_size);
	}

	if(((MarshalMemberCreateParam *)user)->data == NULL)
	{
		for(i = 0; i < array; i++)
			memset(&write_buffer[i * new_size + old_size], 0, data_size);
	}else if(((MarshalMemberCreateParam *)user)->type == MARSHAL_TYPE_TEXT)
	{
		for(j = 0; j < data_size - 1 && ((MarshalMemberCreateParam *)user)->data[j] != 0; j++);
		for(i = 0; i < array; i++)
		{
			memcpy(&write_buffer[i * new_size + old_size], ((MarshalMemberCreateParam *)user)->data, j);
			memset(&write_buffer[i * new_size + old_size + j], 0, data_size - j);
		}
	}else
	{
		for(i = 0; i < array; i++)
			memcpy(&write_buffer[i * new_size + old_size], ((MarshalMemberCreateParam *)user)->data, data_size);
	}
	return MARSHAL_PACK_ALLOCATION_HEADER_SIZE + array * new_size;
}

uint marshal_struct_member_add_old(MarshalHandleHeader *h, char *member_name, MarshalTypeID struct_id, uint32 type, boolean indirection, uint32 vector, uint32 unit, void *default_value, char *comment)
{
	MarshalMemberCreateParam param;
	MarshaParseParams parse_params;
	uint i;
	param.member_name = member_name;
	param.struct_id = struct_id;
	param.type = type;
	param.vector = vector;
	param.indirection = indirection;
	param.unit = unit;
	param.comment = comment;
	param.found_struct = MARSHAL_TYPE_CUSTOM_ID_START;
	param.id = 0;
	param.struct_size = 0;
	param.data = default_value;
	parse_params.test_func[MARSHAL_BTO_STRUCT_HEADER] = marshal_struct_find_named_parse_func;
	parse_params.test_func[MARSHAL_BTO_STRUCT_MEMBER] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_ORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_UNORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ALLOCATION] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_1] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_2] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_3] = NULL;
	parse_params.test_func[MARSHAL_BTO_END_OF_RECORD] = marshal_struct_end_parse_func;
	parse_params.write_func = marshal_member_write_func;
	marshal_handle_parse3(h, 0, 0, &parse_params, &param);


	parse_params.test_func[MARSHAL_BTO_STRUCT_HEADER] = NULL;
	parse_params.test_func[MARSHAL_BTO_ALLOCATION] = marshal_member_allocation_insert;
	parse_params.test_func[MARSHAL_BTO_END_OF_RECORD] = NULL;
	parse_params.write_func = marshal_member_insert_write_func;
	marshal_handle_parse3(h, 1, 0, &parse_params, &param);
	return param.id;
}



MarshalParseFuncCommand marshal_struct_find_member_remove_parse_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	char *member_name, *s;
	size_t member_size; 
	uint i;
	member_name = marshal_member_name_old(buffer);
	s = ((MarshalMemberCreateParam *)user)->member_name;
	for(i = 0; member_name[i] == s[i] && s[i] != 0; i++);
	if(member_name[i] == s[i])
	{
		member_size = marshal_member_sizeof(buffer);
		((MarshalMemberCreateParam *)user)->content_size = member_size;
		((MarshalMemberCreateParam *)user)->offset = ((MarshalMemberCreateParam *)user)->struct_size;
		((MarshalMemberCreateParam *)user)->struct_size += member_size;
		params->test_func[MARSHAL_BTO_STRUCT_MEMBER] = marshal_member_count_func;
		return MARSHAL_PFC_FREE;
	}
	((MarshalMemberCreateParam *)user)->struct_size += marshal_member_sizeof(buffer);
	return MARSHAL_PFC_KEEP_GOING;
}

MarshalParseFuncCommand marshal_struct_find_stuct_member_remove_parse_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	uint i;
	if(((MarshalMemberCreateParam *)user)->found_struct == ((MarshalMemberCreateParam *)user)->struct_id)
	{
		for(i = 0; i < MARSHAL_BTO_END_OF_RECORD + 1; i++)
			params->test_func[i] = marshal_struct_end_func;
		params->test_func[MARSHAL_BTO_STRUCT_MEMBER] = marshal_struct_find_member_remove_parse_func;
	}else
		((MarshalMemberCreateParam *)user)->found_struct += MARSHAL_TYPE_CUSTOM_ID_GAP;
	return MARSHAL_PFC_KEEP_GOING;
}

MarshalParseFuncCommand marshal_member_allocation_shrink(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	uint type;
	type = marshal_allocation_type(buffer);
	if(((MarshalMemberCreateParam *)user)->struct_id == type)
	{
		size = marshal_allocation_content_sizeof(buffer);
		if(size == 0 || ((MarshalMemberCreateParam *)user)->struct_size == 0)
			size = 1;
		else
			size /= ((MarshalMemberCreateParam *)user)->struct_size;
		*new_size = MARSHAL_PACK_ALLOCATION_HEADER_SIZE + (((MarshalMemberCreateParam *)user)->struct_size - ((MarshalMemberCreateParam *)user)->content_size) * size; 
		return MARSHAL_PFC_SHRINK;
	}
	return MARSHAL_PFC_KEEP_GOING;
}


size_t marshal_member_shrink_write_func(uint8 *buffer, uint8 *prev_buffer,  void *user)
{
	size_t old_size, new_size, array_count, offset, content_size;
	uint32 i, overlap_count, allocation_id;	
	uint8 *write_buffer;
	allocation_id = marshal_allocation_allocation_id(prev_buffer);
	old_size = marshal_allocation_content_sizeof(prev_buffer);
	array_count = old_size / ((MarshalMemberCreateParam *)user)->struct_size;
	content_size = ((MarshalMemberCreateParam *)user)->content_size;
	new_size = ((MarshalMemberCreateParam *)user)->struct_size - ((MarshalMemberCreateParam *)user)->content_size;
	offset = ((MarshalMemberCreateParam *)user)->offset;
	write_buffer = marshal_allocation_write(buffer, new_size * array_count, 
									 ((MarshalMemberCreateParam *)user)->found_struct, 
									 allocation_id);

	if(buffer != prev_buffer)
	{
		if(offset != 0)
			memcpy(write_buffer, prev_buffer, offset);
		write_buffer += offset;
		prev_buffer += offset + content_size;
		for(i = 1; i < array_count; i++)
		{
			memcpy(write_buffer, prev_buffer, new_size);
			write_buffer += new_size;
			prev_buffer += old_size;
		}
		memcpy(write_buffer, prev_buffer, ((MarshalMemberCreateParam *)user)->struct_size - (offset + ((MarshalMemberCreateParam *)user)->content_size));
	}else
	{
		write_buffer += offset;
		prev_buffer += offset + content_size;
		overlap_count = (old_size / (old_size - new_size) + 1);
		if(overlap_count > array_count)
			overlap_count = array_count;
		for(i = 1; i < overlap_count; i++)
		{
			memmove(write_buffer, prev_buffer, new_size);
			write_buffer += new_size;
			prev_buffer += old_size;
		}
		for(; i < array_count; i++)
		{
			memcpy(write_buffer, prev_buffer, new_size);
			write_buffer += new_size;
			prev_buffer += old_size;
		}
		memmove(write_buffer, prev_buffer, ((MarshalMemberCreateParam *)user)->struct_size - (offset + ((MarshalMemberCreateParam *)user)->content_size));
	}
	return MARSHAL_PACK_ALLOCATION_HEADER_SIZE + new_size * array_count;
}



uint marshal_struct_member_remove(MarshalHandleHeader *h, char *member_name, MarshalTypeID struct_id)
{
	MarshalMemberCreateParam param;
	MarshaParseParams parse_params;
	uint i;
	param.member_name = member_name;
	param.struct_id = struct_id;
	param.found_struct = MARSHAL_TYPE_CUSTOM_ID_START;
	param.id = 0;
	param.struct_size = 0;
	
	parse_params.test_func[MARSHAL_BTO_STRUCT_HEADER] = marshal_struct_find_stuct_member_remove_parse_func;
	parse_params.test_func[MARSHAL_BTO_STRUCT_MEMBER] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_ORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_UNORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ALLOCATION] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_1] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_2] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_3] = NULL;
	parse_params.test_func[MARSHAL_BTO_END_OF_RECORD] = marshal_struct_end_parse_func;
	parse_params.write_func = NULL;
	marshal_handle_parse3(h, 0, 0, &parse_params, &param);

	parse_params.test_func[MARSHAL_BTO_STRUCT_HEADER] = NULL;
	parse_params.test_func[MARSHAL_BTO_ALLOCATION] = marshal_member_allocation_shrink;
	parse_params.test_func[MARSHAL_BTO_END_OF_RECORD] = NULL;
	parse_params.write_func = marshal_member_shrink_write_func;
	marshal_handle_parse3(h, 1, 0, &parse_params, &param);
	return param.id;
}



typedef struct{
	char *member_name;
	MarshalTypeID struct_id;
	MarshalTypeID found_struct;
	uint32 *out_type;
	boolean *out_indirection; 
	uint32 *out_vector; 
	uint32 *out_unit;
	size_t *out_offset;
	size_t *out_struct_size;
	char **out_comment;
}MarshalMemberLookupParam;

MarshalParseFuncCommand marshal_struct_member_lookup_member_after_parse_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	((MarshalMemberLookupParam *)user)->out_struct_size += marshal_member_sizeof(buffer);
	return MARSHAL_PFC_KEEP_GOING;
}

MarshalParseFuncCommand marshal_struct_member_lookup_member_before_parse_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	char *member_name, *s;
	uint i;
	member_name = marshal_member_name_old(buffer);
	s = ((MarshalMemberLookupParam *)user)->member_name;
	for(i = 0; member_name[i] == s[i] && s[i] != 0; i++);
	if(member_name[i] == s[i])
	{		
		if(((MarshalMemberLookupParam *)user)->out_type != NULL)
			*((MarshalMemberLookupParam *)user)->out_type = marshal_member_storage_type(buffer);
		if(((MarshalMemberLookupParam *)user)->out_indirection != NULL)
			*((MarshalMemberLookupParam *)user)->out_indirection = marshal_member_indirection(buffer);
		if(((MarshalMemberLookupParam *)user)->out_vector != NULL)
			*((MarshalMemberLookupParam *)user)->out_vector = marshal_member_vector(buffer);
		if(((MarshalMemberLookupParam *)user)->out_unit != NULL)
			*((MarshalMemberLookupParam *)user)->out_unit = marshal_member_unit_type(buffer);
		if(((MarshalMemberLookupParam *)user)->out_comment != NULL)
			*((MarshalMemberLookupParam *)user)->out_comment = marshal_member_comment(buffer);
		*((MarshalMemberLookupParam *)user)->out_offset = ((MarshalMemberLookupParam *)user)->out_struct_size;
		params->test_func[MARSHAL_BTO_STRUCT_MEMBER] = marshal_struct_member_lookup_member_after_parse_func;
		((MarshalMemberLookupParam *)user)->member_name = NULL;
	}
	((MarshalMemberLookupParam *)user)->out_struct_size += marshal_member_sizeof(buffer);
	return MARSHAL_PFC_KEEP_GOING;
}

MarshalParseFuncCommand marshal_struct_member_lookup_stuct_parse_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	uint i;
	if(((MarshalMemberCreateParam *)user)->found_struct == ((MarshalMemberCreateParam *)user)->struct_id)
	{
		for(i = 0; i < MARSHAL_BTO_END_OF_RECORD + 1; i++)
			params->test_func[i] = marshal_struct_end_func;
		params->test_func[MARSHAL_BTO_STRUCT_MEMBER] = marshal_struct_member_lookup_member_before_parse_func;
	}else
		((MarshalMemberCreateParam *)user)->found_struct += MARSHAL_TYPE_CUSTOM_ID_GAP;
	return MARSHAL_PFC_KEEP_GOING;
}


boolean marshal_struct_member_lookup(MarshalHandleHeader *h, MarshalTypeID struct_id, char *member_name, uint32 *type, boolean *indirection, uint32 *vector, uint32 *unit, size_t *offset, size_t *struct_size, char **comment)
{
	MarshalMemberLookupParam param;
	MarshaParseParams parse_params;
	size_t internal_offset = 0, internal_struct_size;
	uint i;
	if(struct_size == NULL)
		struct_size = &internal_struct_size;
	if(offset == NULL)
		offset = &internal_offset;
	param.member_name = member_name;
	param.struct_id = struct_id;
	param.found_struct = MARSHAL_TYPE_CUSTOM_ID_START;
	param.out_type = type;
	param.out_indirection = indirection;
	param.out_vector = vector;
	param.out_unit = unit;
	param.out_offset = offset;
	param.out_struct_size = struct_size;
	param.out_comment = comment;	
	parse_params.test_func[MARSHAL_BTO_STRUCT_HEADER] = marshal_struct_member_lookup_stuct_parse_func;
	parse_params.test_func[MARSHAL_BTO_STRUCT_MEMBER] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_ORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_UNORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ALLOCATION] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_1] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_2] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_3] = NULL;
	parse_params.test_func[MARSHAL_BTO_END_OF_RECORD] = marshal_struct_end_parse_func;
	parse_params.write_func = NULL;
	marshal_handle_parse3(h, 0, 0, &parse_params, &param);
	return param.member_name == NULL;
}



/* read */


MarshalParseFuncCommand marshal_member_access_number_allocation_find(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	uint id;
	id = marshal_allocation_allocation_id(buffer);

	if(((MarshalMemberCreateParam *)user)->id == marshal_allocation_allocation_id(buffer))
	{
		((MarshalMemberCreateParam *)user)->type = marshal_allocation_type(buffer);
		((MarshalMemberCreateParam *)user)->data = buffer;
		((MarshalMemberCreateParam *)user)->content_size = marshal_allocation_content_sizeof(buffer);
		return MARSHAL_PFC_DONE;
	}
	return MARSHAL_PFC_KEEP_GOING;
}




MarshalParseFuncCommand marshal_struct_read_find_struct_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	uint i;
	if(((MarshalMemberCreateParam *)user)->found_struct == ((MarshalMemberCreateParam *)user)->id)
	{
		for(i = 0; i < MARSHAL_BTO_END_OF_RECORD + 1; i++)
			params->test_func[i] = marshal_struct_end_func; // FIX ME
		if(((MarshalMemberCreateParam *)user)->member_name == NULL)
			params->test_func[MARSHAL_BTO_STRUCT_MEMBER] = marshal_member_count_func;
		else
			params->test_func[MARSHAL_BTO_STRUCT_MEMBER] = marshal_member_count_find_func;
	}else
		((MarshalMemberCreateParam *)user)->found_struct += MARSHAL_TYPE_CUSTOM_ID_GAP;
	return MARSHAL_PFC_KEEP_GOING;
}

MarshalParseFuncCommand marshal_enum_lookup_unorderd_count_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	if(((MarshalMemberCreateParam *)user)->struct_counter == ((MarshalMemberCreateParam *)user)->type)
	{
		boolean orderd;
		uint count, i, type;
		size_t offset;
		marshal_enum_unpack_header(buffer, &type, &count, &offset);
		if(count <= ((MarshalMemberCreateParam *)user)->enum_order)
		{
			((MarshalMemberCreateParam *)user)->struct_name = "Invalid Enum";
			((MarshalMemberCreateParam *)user)->enum_unorderd = 0;
			return MARSHAL_PFC_DONE;
		}
		((MarshalMemberCreateParam *)user)->type = type;
		((MarshalMemberCreateParam *)user)->data = &buffer[offset + (((MarshalMemberCreateParam *)user)->enum_order << marshal_type_shift[type])];
		return MARSHAL_PFC_DONE;
	}
	((MarshalMemberCreateParam *)user)->struct_counter += MARSHAL_TYPE_CUSTOM_ID_GAP;
	return MARSHAL_PFC_KEEP_GOING;
}

boolean marshal_member_access_number_write(uint8 *allocation_buffer, uint8 *input_buffer, MarshalTypeID allocation_type, size_t struct_size, size_t index, size_t offset, MarshalTypeID read_type, uint vector)
{
	allocation_buffer = &allocation_buffer[offset];
	if(allocation_type == read_type)
		memcpy(&allocation_buffer[struct_size * index], input_buffer, marshal_type_size[allocation_type] * vector);
	else
	{
		if(allocation_type < MARSHAL_TYPE_END_OF_NUMBERS && allocation_type < MARSHAL_TYPE_END_OF_NUMBERS)
		{
			if(vector == 1)
				marshal_generated_lookup_table[allocation_type << 4 | read_type](input_buffer, &allocation_buffer[struct_size * index]);
			else
				marshal_generated_lookup_table_vector[allocation_type << 4 | read_type](input_buffer, &allocation_buffer[struct_size * index], vector);
			return TRUE;
		}
		return FALSE;
	}
	return TRUE;
}

boolean marshal_member_access_number_read(uint8 *allocation_buffer, uint8 *output_buffer, MarshalTypeID allocation_type, size_t struct_size, size_t index, size_t offset, MarshalTypeID read_type, uint vector)
{
	allocation_buffer = &allocation_buffer[offset];
	if(allocation_type == read_type)
		memcpy(output_buffer, &allocation_buffer[struct_size * index], marshal_type_size[allocation_type] * vector);
	else
	{
		if(allocation_type < MARSHAL_TYPE_END_OF_NUMBERS && allocation_type < MARSHAL_TYPE_END_OF_NUMBERS)
		{
			if(vector == 1)
				marshal_generated_lookup_table[allocation_type << 4 | read_type](&allocation_buffer[struct_size * index], output_buffer);
			else
				marshal_generated_lookup_table_vector[allocation_type << 4 | read_type](&allocation_buffer[struct_size * index], output_buffer, vector);
			return TRUE;
		}
		return FALSE;
	}
	return TRUE;
}

boolean marshal_member_access_number_internal(MarshalHandleHeader *h, char *member_name, MarshalTypeID allocation_type, uint64 allocation_size, uint8 *allocation_data, uint32 index, MarshalType type, uint32 vector, void *value, boolean write)
{
	boolean indirection = FALSE;
	uint32 data_vector = 1;
	size_t offset = 0, struct_size;

	if(allocation_type < MARSHAL_TYPE_END_OF_NUMBERS)
	{
		type = allocation_type;
		struct_size = marshal_type_size[allocation_type];
	}else if(allocation_type >= MARSHAL_TYPE_CUSTOM_ID_START)
	{
		switch(allocation_type & MARSHAL_TYPE_CUSTOM_ID_MASK)
		{
			case MARSHAL_TYPE_CUSTOM_ID_OFFSET_STRUCT :
				if(member_name == NULL)
					return FALSE;
				if(!marshal_struct_member_lookup(h, allocation_type, member_name, &allocation_type, &indirection, &data_vector, NULL, &offset, &struct_size, NULL))
					return FALSE;
			break;
			case MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD :
				type = MARSHAL_TYPE_UINT8;
				struct_size = marshal_type_size[type];
			break;
			case MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD :
				type = MARSHAL_TYPE_UINT8;
				struct_size = marshal_type_size[type];
			break;
			default :
				return FALSE;
		}
	}
	if(indirection)
	{
		MarshalAllocationID allocation_id;
		memcpy(&allocation_id, &allocation_data[struct_size * index + offset], sizeof(MarshalAllocationID));
		if(allocation_id == MARSHAL_ALLOCATION_NULL)
			return FALSE;
//		if(!marshal_allocation_get_old(h, &allocation_type, &allocation_size, &allocation_data, allocation_id))
//			return FALSE;
		return marshal_member_access_number_internal(h, NULL, allocation_type, allocation_size, allocation_data, index, type, vector, value, write);
	}else
	{
		if(write)
			return marshal_member_access_number_write(allocation_data, value, allocation_type, struct_size, index, offset, type, vector);
		else
			return marshal_member_access_number_read(allocation_data, value, allocation_type, struct_size, index, offset, type, vector);
	}
}



boolean marshal_member_access_number_old(MarshalHandleHeader *h, char *member_name, MarshalAllocationID allocation_id, uint32 index, MarshalType type, uint32 vector, void *value, boolean write)
{
	MarshalMemberCreateParam param;
	MarshaParseParams parse_params;
	uint8 *buffer, enum_value;
	uint i;

	parse_params.test_func[MARSHAL_BTO_STRUCT_HEADER] = NULL;
	parse_params.test_func[MARSHAL_BTO_STRUCT_MEMBER] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_ORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_UNORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ALLOCATION] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_1] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_2] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_3] = NULL;
	parse_params.test_func[MARSHAL_BTO_END_OF_RECORD] = NULL;
	if(allocation_id > 1 || TRUE) // FIX ME
	{
		parse_params.test_func[MARSHAL_BTO_ALLOCATION] = marshal_member_access_number_allocation_find;
		param.data = NULL;
		param.id = allocation_id;
		marshal_handle_parse3(h, 1, 0, &parse_params, &param);
		if(param.data == NULL)
			return FALSE;
		buffer = &param.data[MARSHAL_PACK_ALLOCATION_HEADER_SIZE];	
	}else
	{
		param.type = MARSHAL_TYPE_ROOT_STRUCT;
		param.id = 1;
	}
	param.indirection = FALSE;
	param.offset = 0;

	if(param.type >= MARSHAL_TYPE_CUSTOM_ID_START)
	{
		if((param.type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_STRUCT) // Struct;
		{
			param.offset = 0xFFFFFFFF;
			param.id = param.type;
			param.struct_size = 0;
			param.found_struct = MARSHAL_TYPE_CUSTOM_ID_START;
			param.member_name = member_name;
			parse_params.test_func[MARSHAL_BTO_STRUCT_HEADER] = marshal_struct_read_find_struct_func;
			marshal_handle_parse3(h, 0, 0, &parse_params, &param);
			parse_params.test_func[MARSHAL_BTO_STRUCT_HEADER] = NULL;
			if(!param.indirection)
			{
				if(param.offset == 0xFFFFFFFF)
					return FALSE;
				param.content_size /= marshal_type_size[param.type];
			}else
			{
				memcpy(&allocation_id, &buffer[param.struct_size * index + param.offset], sizeof(uint32));
				return marshal_member_access_number_old(h, member_name, allocation_id, index, type, vector, value, write);
			//	allocation_id =                               
			}
		}else
			param.struct_size = 1;
	}else
		param.struct_size = marshal_type_size[param.type];

	if(param.type >= MARSHAL_TYPE_CUSTOM_ID_START)
	{
		uint test;
		test = (param.type & MARSHAL_TYPE_CUSTOM_ID_MASK);
		if((param.type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD) 
		{
			param.type = MARSHAL_TYPE_UINT8;
			param.offset = 0;
			param.struct_size = marshal_type_size[param.type];
			param.content_size >>= marshal_type_shift[param.type];

		}else if((param.type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD) 
		{
			param.enum_order = buffer[param.struct_size * index + param.offset];
			for(i = 0; i < MARSHAL_BTO_END_OF_RECORD + 1; i++)
				parse_params.test_func[i] = NULL;
			parse_params.test_func[MARSHAL_BTO_ENUM_UNORDERD] = marshal_enum_lookup_unorderd_count_func;
			param.struct_counter = MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD;
			marshal_handle_parse3(h, 0, 0, &parse_params, &param);
			param.offset = 0;
			param.struct_size = marshal_type_size[param.type];
			param.content_size = 1;
			buffer = param.data;
		}
	}else
	{
		param.offset = 0;
		param.struct_size = marshal_type_size[param.type];
		param.content_size >>= marshal_type_shift[param.type];
	}

	if(index >= param.content_size)
		return FALSE;
	if(write)
	{
		if(param.type == type)
			memcpy(&buffer[param.struct_size * index + param.offset], value, marshal_type_size[type] * vector);
		else
		{
			if(param.type < MARSHAL_TYPE_END_OF_NUMBERS && param.type < MARSHAL_TYPE_END_OF_NUMBERS)
			{
				if(vector == 1)
					marshal_generated_lookup_table[type << 4 | param.type](value, &buffer[param.struct_size * index + param.offset]);
				else
					marshal_generated_lookup_table_vector[type << 4 | param.type](value, &buffer[param.struct_size * index + param.offset], vector);
				return TRUE;
			}
		}
	}else
	{
		if(param.type == type)
			memcpy(value, &buffer[param.struct_size * index + param.offset], marshal_type_size[type] * vector);
		else
		{
			if(param.type < MARSHAL_TYPE_END_OF_NUMBERS && param.type < MARSHAL_TYPE_END_OF_NUMBERS)
			{
				if(vector == 1)
					marshal_generated_lookup_table[param.type << 4 | type](&buffer[param.struct_size * index + param.offset], value);
				else
					marshal_generated_lookup_table_vector[param.type << 4 | type](&buffer[param.struct_size * index + param.offset], value, vector);
				return TRUE;
			}
		}
	}
	return FALSE;
}



		
boolean marshal_member_qurey_or_create_number(MarshalHandleHeader *h, char *member_name, uint32 allocation_id, uint32 index, MarshalType type, uint32 vector, uint unit, void *value, char *comment)
{
	if(marshal_member_access_number_old(h, member_name, allocation_id, index, type, vector, value, FALSE))
		return TRUE;
	marshal_struct_member_add_old(h, member_name, NULL, type, FALSE, vector, unit, value, comment);
}

/* print */

MarshalParseFuncCommand marshal_print_parse_func(uint8 *buffer, size_t *size, size_t *new_size, void *user)
{	
	uint type;
	if(buffer == NULL)
		return MARSHAL_PFC_KEEP_GOING;
	*size = marshal_block_size(buffer);
	marshal_print_struct(buffer, *size);
	return MARSHAL_PFC_KEEP_GOING;
}

void marshal_print_old(MarshalHandleHeader *h)
{
//	marshal_handle_parse2(h, 0, 0, marshal_print_parse_func, NULL, NULL);
}

#endif