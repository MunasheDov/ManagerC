#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#define MARSHAL_INTERNAL
#include "marshal.h"

uint8 *marshal_allocation_allocate_raw(MarshalHandleHeader *h, size_t content_size, MarshalTypeID type, MarshalAllocationID *allocation_id, uint32 dimensions[MARSHAL_LIMIT_ALLOCATION_DIMENSIONS_FOLD_MAX], uint dimension_fold_count)
{
	size_t size, max_size;
	uint8 *buffer;

#ifdef MARSHAL_DEBUG
	if(h->flags & MARSHAL_HF_STATIC_DATA)
	{
		printf("Marshal Error: trying to allocate a write protected handle.\n");
		return NULL;
	}

	if(dimension_fold_count > 7)
	{
		printf("Marshal Error: allocation has to be between 1 and 8 dimensions.\n");
		return NULL;
	}
#endif

	*allocation_id = h->pointer_next++;
	size = max_size = MARSHAL_PACK_ALLOCATION_PACK_SIZE_GET(content_size, dimension_fold_count);
	buffer = marshal_handle_add_to_end(h, MARSHAL_BT_ALLOCATION, size, max_size);
	if(buffer == NULL)
	{
		h->pointer_next--;
		return NULL;
	}
	h->flags |= MARSHAL_HF_UPDATED_DATA;
	return marshal_pack_allocation_pack(buffer, content_size, type, *allocation_id, dimensions, dimension_fold_count);
}

uint8 *marshal_allocation_allocate(MarshalHandleHeader *h, size_t array_length, MarshalTypeID type, MarshalAllocationID *allocation_id, uint32 dimensions[MARSHAL_LIMIT_ALLOCATION_DIMENSIONS_FOLD_MAX], uint dimension_fold_count, boolean initialize)
{
	size_t i, size, max_size, size_of, content_size;
	uint8 *data, *buffer, *struct_pointer = NULL;
	uint block;
#ifdef MARSHAL_DEBUG
	if(array_length == 0)
	{
		printf("Marshal Error: Allocations can not have a vector length of zero.\n");
		return NULL;
	}
	if(h->flags & MARSHAL_HF_STATIC_DATA)
	{
		printf("Marshal Error: trying to allocate a write protected handle.\n");
		return NULL;
	}
	if(dimension_fold_count > 7)
	{
		printf("Marshal Error: allocation has to be between 1 and 8 dimensions.\n");
		return NULL;
	}
#endif

	if(type < MARSHAL_TYPE_CUSTOM_ID_START)
	{
		if(type < MARSHAL_TYPE_END_OF_KNOWN)
			size_of = marshal_type_size[type];
		else
		{
#ifdef MARSHAL_DEBUG
			printf("Marshal Error: marshal_allocation_allocate with unkown base type\n");
#endif
			return NULL;
		}
		if(type == MARSHAL_TYPE_POINTER_NUMBER || type == MARSHAL_TYPE_POINTER_TEXT)
		{
#ifdef MARSHAL_DEBUG
			printf("Marshal Error: marshal_allocation_allocate with can not contain pointer types\n");
#endif
			return NULL;
		}
	}else if((type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_STRUCT)
	{
		struct_pointer = marshal_handle_parse_struct_find(h, type);
		if(struct_pointer == NULL)
		{
#ifdef MARSHAL_DEBUG
			printf("Marshal Error: marshal_allocation_allocate with unkown struct type\n");
#endif		
			return 0;
		}
		size_of = marshal_struct_unpack_sizeof(struct_pointer);
	}else if((type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_UNION)
	{			
#ifdef MARSHAL_DEBUG
			printf("Marshal Error: marshal_allocation_allocate can not have a union type \n");
#endif		
			return 0;
	}else
	{
#ifdef MARSHAL_DEBUG
		if((type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD)
			if(marshal_handle_memory_find(h, MARSHAL_BT_ENUM_ORDERD, 0, &size) == NULL)
				printf("Marshal Error: marshal_allocation_allocate with unkown orderd enum type\n");
		if((type & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD)
			if(marshal_handle_memory_find(h, MARSHAL_BT_ENUM_UNORDERD, 0, &size) == NULL)
				printf("Marshal Error: marshal_allocation_allocate with unkown orderd enum type\n");
#endif
		size_of = 1;
	}

	content_size = array_length * size_of;
	size = max_size = MARSHAL_PACK_ALLOCATION_PACK_SIZE_GET(content_size, dimension_fold_count);
	if(type == MARSHAL_TYPE_ROOT_STRUCT)
		max_size <<= 4;
	data = marshal_handle_add_to_end(h, MARSHAL_BT_ALLOCATION, size, max_size);
	if(data == NULL)
		return NULL;

	*allocation_id = h->pointer_next++;
	buffer = marshal_pack_allocation_pack(data, content_size, type, *allocation_id, dimensions, dimension_fold_count);
	if(initialize)
	{
		if(struct_pointer != NULL && marshal_struct_unpack_default_value(struct_pointer, buffer, &size_of))
		{
			for(i = 1; i < array_length; i++)
				memcpy(&buffer[i * size_of], buffer, size_of);
		}else
			memset(buffer, 0, content_size);
	}	
	h->flags |= MARSHAL_HF_UPDATED_DATA;
	return buffer;
}

typedef struct{
	uint8 *data;
	size_t new_size;
	MarshalHandleHeader *h;
	boolean retain_content;
	boolean found;
	MarshalAllocationID allocation_id;
}MarshalAllocationReallocParam;

MarshalParseFuncOutput marshal_allocation_reallocate_shrink_test_func(uint8 *data, size_t *add, size_t *new_size, void *user)
{
	MarshalAllocationReallocParam *params;
	params = (MarshalAllocationReallocParam *)user;
	size_t header_size;
	*add = MARSHAL_PACK_ALLOCATION_UNPACK_SIZE_GET(data);
	if(params->allocation_id != MARSHAL_PACK_ALLOCATION_ID_GET(data))
		return MARSHAL_P_NONE;
	header_size = MARSHAL_PACK_ALLOCATION_HEADER_SIZE(data);
	params->data = data + header_size;
	if(params->new_size + header_size < *add)
	{
		*new_size = params->new_size + header_size;
		marshal_pack_allocation_pack_size_only(data, params->new_size);		
		return MARSHAL_P_FOUND_AND_STOP;
	}
	if(params->new_size + header_size == *add)
		return MARSHAL_P_NONE_AND_STOP;
	params->found = TRUE;
	return MARSHAL_P_NONE_AND_STOP;
}

MarshalParseFuncOutput marshal_allocation_reallocate_grow_test_func(uint8 *data, size_t *add, size_t *new_size, void *user)
{
	MarshalAllocationReallocParam *params;
	params = (MarshalAllocationReallocParam *)user;
	*add = MARSHAL_PACK_ALLOCATION_UNPACK_SIZE_GET(data);
	if(params->allocation_id != MARSHAL_PACK_ALLOCATION_ID_GET(data))
		return MARSHAL_P_NONE;	
	*new_size = params->new_size + MARSHAL_PACK_ALLOCATION_HEADER_SIZE(data);
	return MARSHAL_P_FOUND_AND_STOP;
}

void marshal_allocation_reallocate_grow_write_func(uint8 *old_data, uint8 *new_data, void *user)
{
	MarshalAllocationReallocParam *params;
	MarshalTypeID type;
	uint8 *struct_pointer;
	size_t i, old_size, size_of, header_size;
	params = (MarshalAllocationReallocParam *)user;
	type = MARSHAL_PACK_ALLOCATION_TYPE_GET(old_data);
	old_size = MARSHAL_PACK_ALLOCATION_UNPACK_SIZE_GET(old_data);
	if(old_data != new_data)
	{

		header_size = MARSHAL_PACK_ALLOCATION_HEADER_SIZE(old_data);
		if(params->retain_content)
			memcpy(new_data, old_data, old_size + header_size);
		else
			memcpy(new_data, old_data, header_size);
		marshal_pack_allocation_pack_size_only(new_data, params->new_size);
		params->data = new_data + header_size;
	}else
		marshal_pack_allocation_pack_size_only(new_data, params->new_size);
	if(params->retain_content)
		memset(&params->data[old_size], 0, params->new_size - old_size);
}

uint8 *marshal_allocation_reallocate(MarshalHandleHeader *h, size_t array_length, MarshalAllocationID allocation_id, boolean retain_content)
{
	MarshalAllocationReallocParam params;
	params.allocation_id = allocation_id;
	params.new_size = array_length;
	params.data = NULL;
	params.retain_content = retain_content;
	params.found = FALSE;
	params.h = h;
	if(h->flags & MARSHAL_HF_STATIC_DATA)
	{
#ifdef MARSHAL_DEBUG
		printf("Marshal Error: trying to allocate a write protected handle.\n");
#endif
		return NULL;
	}
	h->flags |= MARSHAL_HF_UPDATED_DATA;
	marshal_handle_parse_shrink_all(h, MARSHAL_BT_ALLOCATION, marshal_allocation_reallocate_shrink_test_func, &params);
	if(params.found)
		marshal_handle_parse_grow_all(h, MARSHAL_BT_ALLOCATION, marshal_allocation_reallocate_grow_test_func, marshal_allocation_reallocate_grow_write_func, &params);
	return params.data;	
}

boolean marshal_allocation_free(MarshalHandleHeader *h, MarshalAllocationID allocation_id)
{
	h->flags |= MARSHAL_HF_UPDATED_DATA;
	return marshal_handle_parse_erase(h, MARSHAL_BT_ALLOCATION, allocation_id);
}


uint8 *marshal_allocation_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, size_t *content_size, MarshalTypeID *type, uint32 dimensions[MARSHAL_LIMIT_ALLOCATION_DIMENSIONS_FOLD_MAX], uint *dimension_fold_count)
{
	uint i, folds;
	uint8 *data;
	if((data = marshal_handle_parse_allocation_find(h, allocation_id)) == NULL)
		return NULL;
	if(content_size != NULL)
		*content_size = MARSHAL_PACK_ALLOCATION_CONTENT_SIZE_GET(data);
	if(type != NULL)
		*type = MARSHAL_PACK_ALLOCATION_TYPE_GET(data);
	if(dimension_fold_count != NULL)
	{
		folds = ((*data >> 5) & 7);
		data = &data[MARSHAL_PAO_DIM_START];
		*dimension_fold_count = folds;
		for(i = 0; i < folds; i++)
		{
			*dimensions = ((uint32)data[0]) |
							(((uint32)data[1]) << 8) |
							(((uint32)data[2]) << 16) |
							(((uint32)data[3]) << 24);
			data += 4;
			dimensions++;
		}
		return data;
	}
	return &data[MARSHAL_PACK_ALLOCATION_HEADER_SIZE(data)];
}


MarshalAllocationID marshal_allocation_iterator(MarshalHandleHeader *h, size_t *offset, size_t *content_size, MarshalTypeID *type)
{
	MarshalAllocationID allocation_id;
	size_t size;
	uint8 *data;
	if(*offset == ~0)
		return 0;

	data = marshal_handle_memory_find(h, MARSHAL_BT_ALLOCATION, *offset, &size);
	if(data == 0)
		return MARSHAL_ALLOCATION_NULL;

	allocation_id = MARSHAL_PACK_ALLOCATION_ID_GET(data);

	if(content_size != NULL)
		*content_size = MARSHAL_PACK_ALLOCATION_CONTENT_SIZE_GET(data);
	if(type != NULL)
		*type = MARSHAL_PACK_ALLOCATION_TYPE_GET(data);
	allocation_id = MARSHAL_PACK_ALLOCATION_ID_GET(data);
	*offset += MARSHAL_PACK_ALLOCATION_UNPACK_SIZE_GET(data);

	return allocation_id;
}

MarshalParseFuncOutput marshal_allocation_delete_reference_to_type_test_func(uint8 *data, size_t *add, void *user)
{
	MarshalTypeID type;
	type = MARSHAL_PACK_ALLOCATION_TYPE_GET(data);
	*add = MARSHAL_PACK_ALLOCATION_UNPACK_SIZE_GET(data);
	if(*(uint32 *)user == type)
	{
		if(type >= MARSHAL_TYPE_CUSTOM_ID_START && type & 2)
			return MARSHAL_P_FOUND_AND_KEEP_GOING;
	}
	return MARSHAL_P_NONE;
}

void marshal_allocation_delete_reference_to_type(MarshalHandleHeader *h, MarshalTypeID id)
{
	uint32 type;
	type = id;
	marshal_handle_parse_erase_all(h, MARSHAL_BT_STRUCT, marshal_allocation_delete_reference_to_type_test_func, &type);
}
