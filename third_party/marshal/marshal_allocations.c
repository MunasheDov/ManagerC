#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#define MARSHAL_INTERNAL
#include "marshal.h"

#ifdef DEPRICATED

typedef struct{
	char *struct_name;
	uint32 type;
	size_t size;
	uint8 **data;
	uint struct_counter;
	uint allocation_id;
}MarshalAllocationCreateParam;

/* create allocation */

size_t marshal_allocation_create_write_func(uint8 *buffer, uint8 *prev_buffer, void *user)
{
	uint8 *data;
	data = marshal_allocation_write(buffer, ((MarshalAllocationCreateParam *)user)->size, 
									 ((MarshalAllocationCreateParam *)user)->type, 
									 ((MarshalAllocationCreateParam *)user)->allocation_id);

	if(((MarshalAllocationCreateParam *)user)->data == NULL)
		memset(data, 0, ((MarshalAllocationCreateParam *)user)->size);
	else
		*((MarshalAllocationCreateParam *)user)->data = data;
	return MARSHAL_PACK_ALLOCATION_HEADER_SIZE + ((MarshalAllocationCreateParam *)user)->size;
}

MarshalParseFuncCommand marshal_allocation_create_end_parse_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	*new_size = MARSHAL_PACK_ALLOCATION_HEADER_SIZE + ((MarshalAllocationCreateParam *)user)->size;
	return MARSHAL_PFC_INSERT_AFTER;
}



MarshalParseFuncCommand marshal_allocation_create_member_done_parse_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	uint i;
	for(i = 0; i < MARSHAL_BTO_END_OF_RECORD; i++)
		params->test_func[i] = NULL;
	return MARSHAL_PFC_KEEP_GOING;
}

MarshalParseFuncCommand marshal_allocation_create_member_count_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	((MarshalAllocationCreateParam *)user)->size += marshal_member_sizeof(buffer);
	return MARSHAL_PFC_KEEP_GOING;
}

MarshalParseFuncCommand marshal_allocation_create_struct_header_parse_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	char *struct_name, *s;
	uint i;
	s = ((MarshalAllocationCreateParam *)user)->struct_name;
	struct_name = marshal_struct_name(buffer);
	for(i = 0; struct_name[i] == s[i] && s[i] != 0; i++);
	if(struct_name[i] == s[i])
	{
		for(i = 0; i < MARSHAL_BTO_END_OF_RECORD; i++)
			params->test_func[i] = marshal_allocation_create_member_done_parse_func;
		params->test_func[MARSHAL_BTO_STRUCT_MEMBER] = marshal_allocation_create_member_count_func;
	}else
		((MarshalAllocationCreateParam *)user)->type++;
	return MARSHAL_PFC_KEEP_GOING;
}


MarshalParseFuncCommand marshal_allocation_create_allocation_parse_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	uint reference_id;
	reference_id = marshal_allocation_allocation_id(buffer);
	if(reference_id >= ((MarshalAllocationCreateParam *)user)->allocation_id)
		((MarshalAllocationCreateParam *)user)->allocation_id = reference_id + 1;
	return MARSHAL_PFC_KEEP_GOING;
}


MarshalAllocationID marshal_allocation_create(MarshalHandleHeader *h, MarshalTypeID type, uint64 size, uint8 **data)
{
	MarshalAllocationCreateParam param;
	MarshaParseParams parse_params;
	uint i;
	param.allocation_id = 1;
	param.struct_counter = 0;
	param.size = size;
	param.type = type;
	param.data = data;
	parse_params.test_func[MARSHAL_BTO_STRUCT_HEADER] = NULL;
	parse_params.test_func[MARSHAL_BTO_STRUCT_MEMBER] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_ORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_UNORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ALLOCATION] = marshal_allocation_create_allocation_parse_func;
	parse_params.test_func[MARSHAL_BTO_RESERVED_1] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_2] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_3] = NULL;
	parse_params.test_func[MARSHAL_BTO_END_OF_RECORD] = marshal_allocation_create_end_parse_func;
	parse_params.write_func = marshal_allocation_create_write_func;
	marshal_handle_parse3(h, 1, 0, &parse_params, &param);
	return (MarshalAllocationID)param.allocation_id;
}

MarshalParseFuncCommand marshal_allocation_resize_parse_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	size_t old_size, resize;	
	MarshalTypeID type;
	uint8 *data;
	uint reference_id;

	reference_id = marshal_allocation_allocation_id(buffer);
	if(reference_id == ((MarshalAllocationCreateParam *)user)->allocation_id)
	{
		old_size = marshal_allocation_content_sizeof(buffer);
		resize = ((MarshalAllocationCreateParam *)user)->size;
		if(old_size == ((MarshalAllocationCreateParam *)user)->size)
		{
			((MarshalAllocationCreateParam *)user)->allocation_id = ~0;
			return MARSHAL_PFC_DONE;
		}
		*new_size = resize + MARSHAL_PACK_ALLOCATION_HEADER_SIZE;
		if(old_size < resize)
			return MARSHAL_PFC_EXTEND_AND_STOP;
		type = marshal_allocation_type(buffer);	
		data = marshal_allocation_write(buffer, ((MarshalAllocationCreateParam *)user)->size, 
										 type, 
										 ((MarshalAllocationCreateParam *)user)->allocation_id);
		((MarshalAllocationCreateParam *)user)->allocation_id = ~0;
		if(((MarshalAllocationCreateParam *)user)->data != NULL)
			*((MarshalAllocationCreateParam *)user)->data = data;
		return MARSHAL_PFC_SHRINK_AND_STOP;
	}
	if(reference_id > ((MarshalAllocationCreateParam *)user)->allocation_id)
	{
		((MarshalAllocationCreateParam *)user)->allocation_id;
		return MARSHAL_PFC_DONE;
	}
	return MARSHAL_PFC_KEEP_GOING;
}

size_t marshal_allocation_resize_write_func(uint8 *buffer, uint8 *prev_buffer, void *user)
{
	MarshalTypeID type;
	uint8 *data;
	type = marshal_allocation_type(buffer);	
	data = marshal_allocation_write(buffer, ((MarshalAllocationCreateParam *)user)->size, 
									 type, 
									 ((MarshalAllocationCreateParam *)user)->allocation_id);
	((MarshalAllocationCreateParam *)user)->allocation_id = ~0;
	if(((MarshalAllocationCreateParam *)user)->data != NULL)
		*((MarshalAllocationCreateParam *)user)->data = data;
	return MARSHAL_PACK_ALLOCATION_HEADER_SIZE + ((MarshalAllocationCreateParam *)user)->size;
}


boolean marshal_allocation_resize(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint64 size, uint8 **data)
{
	MarshalAllocationCreateParam param;
	MarshaParseParams parse_params;
	uint i;
	param.allocation_id = allocation_id;
	param.struct_counter = 0;
	param.size = size;
	param.data = data;
	parse_params.test_func[MARSHAL_BTO_STRUCT_HEADER] = NULL;
	parse_params.test_func[MARSHAL_BTO_STRUCT_MEMBER] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_ORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_UNORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ALLOCATION] = marshal_allocation_resize_parse_func;
	parse_params.test_func[MARSHAL_BTO_RESERVED_1] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_2] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_3] = NULL;
	parse_params.test_func[MARSHAL_BTO_END_OF_RECORD] = NULL;
	parse_params.write_func = marshal_allocation_resize_write_func;
	marshal_handle_parse3(h, 1, 0, &parse_params, &param);
	return (MarshalAllocationID)param.allocation_id == ~0;
}



MarshalParseFuncCommand marshal_allocation_destroy_parse_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	if(*((uint *)user) == marshal_allocation_allocation_id(buffer))
	{
		*((uint *)user) = ~0;
		return MARSHAL_PFC_FREE_AND_STOP;
	}
	return MARSHAL_PFC_KEEP_GOING;
}

boolean marshal_allocation_destroy(MarshalHandleHeader *h, MarshalAllocationID allocation_id)
{
	MarshaParseParams parse_params;
	if(allocation_id == MARSHAL_ALLOCATION_ROOT_ID)
	{
		printf("Marshal ERROR: trying to destroy root allocation with marshal_allocation_destroy.\n");
		return FALSE;
	}
	parse_params.test_func[MARSHAL_BTO_STRUCT_HEADER] = NULL;
	parse_params.test_func[MARSHAL_BTO_STRUCT_MEMBER] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_ORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_UNORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ALLOCATION] = marshal_allocation_destroy_parse_func;
	parse_params.test_func[MARSHAL_BTO_RESERVED_1] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_2] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_3] = NULL;
	parse_params.test_func[MARSHAL_BTO_END_OF_RECORD] = NULL;
	marshal_handle_parse3(h, 1, 0, &parse_params, &allocation_id);
	return allocation_id == ~0;
}

typedef struct{
	MarshalTypeID *type;
	size_t *size;
	MarshalAllocationID allocation_id;
	uint64 *progress;
	uint8 **data;
}MarshalAllocationGetParam;

MarshalParseFuncCommand marshal_allocation_get_parse_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	if(((MarshalAllocationGetParam *)user)->allocation_id == marshal_allocation_allocation_id(buffer))
	{
		if(((MarshalAllocationGetParam *)user)->type != NULL)
			*((MarshalAllocationGetParam *)user)->type = marshal_allocation_type(buffer);
		if(((MarshalAllocationGetParam *)user)->size != NULL)
			*((MarshalAllocationGetParam *)user)->size = marshal_allocation_content_sizeof(buffer);
		((MarshalAllocationGetParam *)user)->allocation_id = ~0;
		if(((MarshalAllocationGetParam *)user)->data != NULL)
			*((MarshalAllocationGetParam *)user)->data = marshal_allocation_content(buffer);
		return MARSHAL_PFC_DONE;
	}
	return MARSHAL_PFC_KEEP_GOING;
}

boolean	marshal_allocation_get_old(MarshalHandleHeader *h, MarshalTypeID *type, uint64 *size, uint8 **data, MarshalAllocationID allocation_id)
{
	MarshalAllocationGetParam params;
	MarshaParseParams parse_params;
	params.size = size;
	params.type = type;
	params.allocation_id = allocation_id;
	parse_params.test_func[MARSHAL_BTO_STRUCT_HEADER] = NULL;
	parse_params.test_func[MARSHAL_BTO_STRUCT_MEMBER] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_ORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_UNORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ALLOCATION] = marshal_allocation_destroy_parse_func;
	parse_params.test_func[MARSHAL_BTO_RESERVED_1] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_2] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_3] = NULL;
	parse_params.test_func[MARSHAL_BTO_END_OF_RECORD] = NULL;
	marshal_handle_parse3(h, 1, 0, &parse_params, &params);
	return params.allocation_id == ~0;
}

MarshalParseFuncCommand marshal_allocation_next_parse_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	if(((MarshalAllocationGetParam *)user)->type != NULL)
		*((MarshalAllocationGetParam *)user)->type = marshal_allocation_type(buffer);
	if(((MarshalAllocationGetParam *)user)->size != NULL)
		*((MarshalAllocationGetParam *)user)->size = marshal_allocation_content_sizeof(buffer);
	((MarshalAllocationGetParam *)user)->allocation_id = marshal_allocation_allocation_id(buffer);
	*((MarshalAllocationGetParam *)user)->progress += size;
	((MarshalAllocationGetParam *)user)->progress = NULL;
	if(((MarshalAllocationGetParam *)user)->data != NULL)
		*((MarshalAllocationGetParam *)user)->data = marshal_allocation_content(buffer);
	return MARSHAL_PFC_DONE;
}


MarshalAllocationID	marshal_allocation_next_get(MarshalHandleHeader *h, MarshalTypeID *type, size_t *size, uint8 **data, uint64 *progress)
{
	MarshalAllocationGetParam params;
	MarshaParseParams parse_params;
	params.size = size;
	params.type = type;
	params.progress = progress;
	params.data = data;
	parse_params.test_func[MARSHAL_BTO_STRUCT_HEADER] = NULL;
	parse_params.test_func[MARSHAL_BTO_STRUCT_MEMBER] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_ORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_UNORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ALLOCATION] = marshal_allocation_next_parse_func;
	parse_params.test_func[MARSHAL_BTO_RESERVED_1] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_2] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_3] = NULL;
	parse_params.test_func[MARSHAL_BTO_END_OF_RECORD] = NULL;
	marshal_handle_parse3(h, 1, *progress, &parse_params, &params);
	if(params.progress == NULL)
		return params.allocation_id;
	return MARSHAL_ALLOCATION_NULL;
}

#endif