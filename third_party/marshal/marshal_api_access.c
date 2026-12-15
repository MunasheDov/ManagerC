#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#define MARSHAL_INTERNAL
#include "marshal.h"


MarshalAccessReturnCode marshal_member_access_number(MarshalHandleHeader *h, char *member_name, MarshalAllocationID allocation_id, uint32 index, MarshalType type, uint32 vector, void *value, boolean write, MarshalStructMember *create)
{
	MarshalConvertParam param;
	size_t allocation_content_size, size_of_member, offset, struct_size;
	MarshalTypeID allocation_type, enum_value_type;
	uint32 tmp;
	uint i, j, enum_slot;
	uint8 *allocation_data, *enum_buffer, *b;
	void *range, *default_value;
	void (*convert_func)(void* read, void* write, MarshalConvertParam * param);

	if((allocation_data = marshal_handle_parse_allocation_find(h, allocation_id)) == NULL)
		return MARSHAL_ARC_ERROR_ALLOCATION_NOT_AVAILABLE;
	allocation_content_size = MARSHAL_PACK_ALLOCATION_CONTENT_SIZE_GET(allocation_data);
	allocation_type = MARSHAL_PACK_ALLOCATION_TYPE_GET(allocation_data);
	allocation_data += MARSHAL_PACK_ALLOCATION_HEADER_SIZE(allocation_data);

	if(write && (h->flags & MARSHAL_HF_STATIC_DATA))
	{
#ifdef MARSHAL_DEBUG
		printf("Marshal Error: Trying to write to a Handle that is write protected.\n");
#endif
		return MARSHAL_ARC_ERROR_HANDLE_WRITE_PROTECTED;
	}

	if(MARSHAL_TYPE_IS_STRUCT(allocation_type))
	{
		if(!marshal_struct_member_lookup_by_name_internal(h, allocation_type, member_name, &allocation_type,
																								&size_of_member,
																								&offset,
																								&struct_size))
		{
			if(create != NULL)
			{
				create->vector = vector;
				create->name = member_name;
				create->type = type;
				if(marshal_struct_member_adds(h, allocation_type, create))					
					return marshal_member_access_number(h, member_name, allocation_id, index, type, vector, value, TRUE, NULL);
				return MARSHAL_ARC_ERROR_NO_SUCH_STRUCT_MEMBER;
			}
			if(h->flags & MARSHAL_HF_STATIC_HEADER)
				return MARSHAL_ARC_ERROR_HANDLE_WRITE_PROTECTED;
			return MARSHAL_ARC_ERROR_NO_SUCH_STRUCT_MEMBER;
		}
		
		if(struct_size == 0 || index >= allocation_content_size / struct_size)
			return MARSHAL_ARC_ERROR_INDEX_OUT_OF_BOUNDS;
		allocation_data = &allocation_data[struct_size * index + offset];
		index = 0; 
		allocation_content_size = size_of_member;
		if(MARSHAL_TYPE_IS_POINTER(allocation_type))
		{
			memcpy(&allocation_id, allocation_data, sizeof(uint32));
			b = NULL;
			if(allocation_id != MARSHAL_ALLOCATION_NULL)
			{
				if((b = marshal_handle_parse_allocation_find_typed(h, allocation_id, allocation_type)) != NULL)
					allocation_type = MARSHAL_PACK_ALLOCATION_TYPE_GET(b);
				else
					b = NULL;
			}
			if(b == NULL)
			{
				if(write)
				{
					allocation_content_size = vector << marshal_type_shift[allocation_type];		
					b = marshal_allocation_allocate_raw(h, allocation_content_size, allocation_type, &allocation_id, NULL, 0);
					memcpy(allocation_data, &allocation_id, sizeof(uint32));
					allocation_data = b;
				}else
				{
					allocation_id = MARSHAL_ALLOCATION_NULL;
					memcpy(allocation_data, &allocation_id, sizeof(uint32));
					memset(value, 0, marshal_type_size[type]);
					return MARSHAL_ARC_ERROR_POINTER_NULL;
				}
			}else
				allocation_data = b + MARSHAL_PACK_ALLOCATION_HEADER_SIZE(b);

		}
		if(MARSHAL_TYPE_IS_ENUM_ORDERD(allocation_type))
			allocation_type = MARSHAL_TYPE_UINT8;
		else if(MARSHAL_TYPE_IS_ENUM_UNORDERD(allocation_type))
		{
			if((allocation_type & 2) != 0) // ENUM
			{
				if(index >= allocation_content_size)
					return MARSHAL_ARC_ERROR_INDEX_OUT_OF_BOUNDS;
				if(write)
				{
					uint8 enum_value_buffer[8];
					if((enum_buffer = marshal_handle_parse_enum_find(h, allocation_type)) == NULL)
						return MARSHAL_ARC_ERROR_ENUM_NOT_FOUND;

					enum_value_type = MARSHAL_PACK_ENUM_UNORDERD_VALUE_TYPE_GET(enum_buffer);
					if(enum_value_type == type)
					{
						for(j = 0; j < allocation_content_size && j < vector; j++)
						{
							enum_slot = marshal_pack_enum_value_slot_get(enum_buffer, &((uint8 *)value)[j << marshal_type_shift[type]]);
							if(enum_slot != ~0)
								((uint8 *)allocation_data)[j] = (uint8)enum_slot;
						}
					}else
					{
						convert_func = marshal_convert_func_simple_get(h, type, 1, MARSHAL_TYPE_INT64, 1, &param);
#ifdef MARSHAL_DEBUG
						if(convert_func == NULL)
							return MARSHAL_ARC_ERROR_TYPE_CAN_NOT_BE_CONVERTED;
#endif
						for(j = 0; j < allocation_content_size && j < vector; j++)
						{
							convert_func(&((uint8 *)value)[j << marshal_type_shift[type]], enum_value_buffer, &param);
							enum_slot = marshal_pack_enum_value_slot_get(enum_buffer, enum_value_buffer);
							if(enum_slot != ~0)
								((uint8 *)allocation_data)[j] = (uint8)enum_slot;
						}
					}
					h->flags |= MARSHAL_HF_UPDATED_DATA;
					return MARSHAL_ARC_SUCCESS;
				} else
				{
					size_t shift, enum_count;
					if((enum_buffer = marshal_handle_parse_enum_find(h, allocation_type)) == NULL)
						return MARSHAL_ARC_ERROR_ENUM_NOT_FOUND;

					enum_value_type = MARSHAL_PACK_ENUM_UNORDERD_VALUE_TYPE_GET(enum_buffer);
					enum_count = MARSHAL_PACK_ENUM_COUNT_GET(enum_buffer);
					shift = marshal_type_shift[enum_value_type];

					convert_func = marshal_convert_func_simple_get(h, enum_value_type, 1, type, 1, &param);
					if(convert_func == NULL)
						return MARSHAL_ARC_ERROR_TYPE_CAN_NOT_BE_CONVERTED;
					enum_buffer = MARSHAL_PACK_ENUM_UNORDERD_NAME_VALUE_ARRAY(enum_buffer);
					for(i = 0; i < allocation_content_size && i < vector; i++)
					{
						if(allocation_data[i] < enum_count)
							convert_func(&enum_buffer[(size_t)allocation_data[i] << shift], &((uint8*)value)[i << marshal_type_shift[type]], &param);
						else
							memset(&((uint8 *)value)[i << marshal_type_size[type]], 0, marshal_type_size[type]);
					}
					if(vector > allocation_content_size)
						memset(&((uint8 *)value)[vector * marshal_type_size[type]], 0, (vector - allocation_content_size) * marshal_type_size[type]);
					return MARSHAL_ARC_SUCCESS;
				}
			}
		}
	}

	if(allocation_type < MARSHAL_TYPE_END_OF_NUMBERS)
	{
		size_of_member = marshal_type_size[allocation_type];
		index <<= marshal_type_shift[allocation_type];
		if(index >= allocation_data)
			return MARSHAL_ARC_ERROR_INDEX_OUT_OF_BOUNDS;
		allocation_content_size -= index;
		allocation_data += index;
		if(write)
		{
			size_of_member = (allocation_content_size >> (marshal_type_shift[allocation_type]));
			if(size_of_member > vector)
				size_of_member = vector;
			convert_func = marshal_convert_func_simple_get(h, type, vector, allocation_type, size_of_member, &param);
			if(convert_func == NULL)
				return MARSHAL_ARC_ERROR_TYPE_CAN_NOT_BE_CONVERTED;
			convert_func(value, allocation_data, &param);
			h->flags |= MARSHAL_HF_UPDATED_DATA;
		}else
		{
			convert_func = marshal_convert_func_simple_get(h, allocation_type, (allocation_content_size >> (marshal_type_shift[allocation_type])), type, vector, &param);
			if(convert_func == NULL)
				return MARSHAL_ARC_ERROR_TYPE_CAN_NOT_BE_CONVERTED;
			convert_func(allocation_data, value, &param);
		}
		return MARSHAL_ARC_SUCCESS;
	}
	return MARSHAL_ARC_ERROR_ILLEGAL_TYPE;
}



MarshalAccessReturnCode marshal_member_access_pointer(MarshalHandleHeader *h, char *member_name, MarshalAllocationID allocation_id, uint32 index, MarshalType pointer_type, MarshalAllocationID *output_pointer_id, boolean write, MarshalStructMember *create)
{
	MarshalConvertParam param;
	size_t allocation_content_size, size_of_member, offset, struct_size;
	MarshalTypeID allocation_type;
	uint32 tmp;
	uint i, j, enum_slot, allocation_indirection;
	uint8 *allocation_data, *enum_buffer;
	void (*convert_func)(void* read, void* write, MarshalConvertParam * param);

	if(!write)
		*output_pointer_id = MARSHAL_ALLOCATION_NULL;

	if((allocation_data = marshal_handle_parse_allocation_find(h, allocation_id)) == NULL)
		return MARSHAL_ARC_ERROR_ALLOCATION_NOT_AVAILABLE;

	allocation_type = MARSHAL_PACK_ALLOCATION_TYPE_GET(allocation_data);
	if(!MARSHAL_TYPE_IS_STRUCT(allocation_type))
		return MARSHAL_ARC_ERROR_ALLOCTION_IS_NOT_A_STRUCT;

	allocation_content_size = MARSHAL_PACK_ALLOCATION_CONTENT_SIZE_GET(allocation_data);
	allocation_data += MARSHAL_PACK_ALLOCATION_HEADER_SIZE(allocation_data);
	if(write && (h->flags & MARSHAL_HF_STATIC_DATA))
	{
#ifdef MARSHAL_DEBUG
		printf("Marshal Error: Trying to write to a Handle that is write protected.\n");
#endif
		return MARSHAL_ARC_ERROR_HANDLE_WRITE_PROTECTED;
	}

	if(!marshal_struct_member_lookup_by_name_internal(h, allocation_type, member_name, &allocation_type,
																							&size_of_member,
																							&offset,
																							&struct_size))
	{
		if(create != NULL)
		{
			for(j = 0; member_name[j] != '\0'; j++)
				if(member_name[j] == '.')
					return MARSHAL_ARC_ERROR_NO_SUCH_STRUCT_MEMBER;
			create->vector = 1;
			create->name = member_name;
			create->type = pointer_type;
			if(marshal_struct_member_adds(h, allocation_type, create))
			{
				if(write && *output_pointer_id != MARSHAL_ALLOCATION_NULL)
					return marshal_member_access_pointer(h, member_name, allocation_id, index, pointer_type, output_pointer_id, TRUE, NULL);
				*output_pointer_id = MARSHAL_ALLOCATION_NULL;
				h->flags |= MARSHAL_HF_UPDATED_DATA;
				return MARSHAL_ARC_SUCCESS;
			}
			if(h->flags & MARSHAL_HF_STATIC_HEADER)
				return MARSHAL_ARC_ERROR_HANDLE_WRITE_PROTECTED;
			return MARSHAL_ARC_ERROR_NO_SUCH_STRUCT_MEMBER;
		}
		return MARSHAL_ARC_ERROR_NO_SUCH_STRUCT_MEMBER;
	}
	if(!MARSHAL_TYPE_IS_POINTER(allocation_type))
		return MARSHAL_ARC_ERROR_TYPE_CAN_NOT_BE_CONVERTED;

	if(struct_size * (index + 1) > allocation_content_size)
		return MARSHAL_ARC_ERROR_INDEX_OUT_OF_BOUNDS;

	allocation_data = &allocation_data[struct_size * index + offset];
	allocation_content_size = size_of_member;

	if(write && output_pointer_id == MARSHAL_ALLOCATION_NULL)
	{
		memcpy(&allocation_data[(index << 2)], &output_pointer_id, sizeof(uint32));
		h->flags |= MARSHAL_HF_UPDATED_DATA;
		return MARSHAL_ARC_SUCCESS;
	}
	if(MARSHAL_TYPE_IS_UNION(allocation_type))
	{
		if(!marshal_union_match_test(h, allocation_type, pointer_type))
			return MARSHAL_ARC_ERROR_TYPE_CAN_NOT_BE_CONVERTED;
	}else if(allocation_type != MARSHAL_TYPE_POINTER_NUMBER && pointer_type != MARSHAL_TYPE_POINTER_NUMBER && pointer_type != allocation_type)
			return MARSHAL_ARC_ERROR_TYPE_CAN_NOT_BE_CONVERTED;
	if(write)
	{
		h->flags |= MARSHAL_HF_UPDATED_DATA;
		memcpy(allocation_data, output_pointer_id, sizeof(uint32));
	}else
		memcpy(output_pointer_id, allocation_data, sizeof(uint32));
	return MARSHAL_ARC_SUCCESS;

}


MarshalAccessReturnCode marshal_member_access_write_text(MarshalHandleHeader *h, char *member_name, MarshalAllocationID allocation_id, uint32 index, char *string, MarshalStructMember *create)
{
	MarshalConvertParam param;
	size_t allocation_content_size, size_of_member, offset, struct_size;
	MarshalAllocationID new_allocation_id;
	MarshalTypeID allocation_type, create_type;
	uint32 tmp, vector;
	uint i, j, enum_slot, string_length;
	uint8 *allocation_data, *enum_buffer, *b, *base_allocation_data;
	void (*convert_func)(void* read, void* write, MarshalConvertParam * param);

	if((allocation_data = marshal_handle_parse_allocation_find(h, allocation_id)) == NULL)
		return MARSHAL_ARC_ERROR_ALLOCATION_NOT_AVAILABLE;
	allocation_content_size = MARSHAL_PACK_ALLOCATION_CONTENT_SIZE_GET(allocation_data);
	allocation_type = MARSHAL_PACK_ALLOCATION_TYPE_GET(allocation_data);
	base_allocation_data = allocation_data;
	allocation_data += MARSHAL_PACK_ALLOCATION_HEADER_SIZE(allocation_data);
	if(h->flags & MARSHAL_HF_STATIC_DATA)
	{
#ifdef MARSHAL_DEBUG
		printf("Marshal Error: Trying to write to a Handle that is write protected.\n");
#endif
		return MARSHAL_ARC_ERROR_HANDLE_WRITE_PROTECTED;
	}

	if(MARSHAL_TYPE_IS_STRUCT(allocation_type))
	{
		if(!marshal_struct_member_lookup_by_name_internal(h, allocation_type, member_name, &allocation_type,
																								&size_of_member,
																								&offset,
																								&struct_size))
		{
			if(create != NULL)
			{
				for(string_length = 0; string[string_length] != '\0'; string_length++);
				vector = create->vector;
				if(++string_length > create->vector)
					vector = string_length;

				create_type = create->type;

				offset = struct_size;
				if(struct_size * index > allocation_content_size)
					return MARSHAL_ARC_ERROR_INDEX_OUT_OF_BOUNDS;

				
				if(vector > 256 && create_type == MARSHAL_TYPE_TEXT)
					create_type = MARSHAL_TYPE_POINTER_TEXT;
				create->name = member_name;
				create->type = create_type;
				if(create_type == MARSHAL_TYPE_TEXT)
				{
					create->vector = vector;
					if(marshal_struct_member_adds(h, allocation_type, create))
					{
						if((allocation_data = marshal_handle_parse_allocation_find(h, allocation_id)) == NULL)
							return MARSHAL_ARC_ERROR_ALLOCATION_NOT_AVAILABLE;
						struct_size += vector;
						allocation_data += MARSHAL_PACK_ALLOCATION_HEADER_SIZE(allocation_data);
						memcpy(&allocation_data[struct_size * index + offset], string, string_length);
						return MARSHAL_ARC_SUCCESS;
					}
					if(h->flags & MARSHAL_HF_STATIC_HEADER)
						return MARSHAL_ARC_ERROR_HANDLE_WRITE_PROTECTED;
					return MARSHAL_ARC_ERROR_NO_SUCH_STRUCT_MEMBER;
				}else if(create_type == MARSHAL_TYPE_POINTER_TEXT)
				{
					create->vector = 1;
					b = marshal_allocation_allocate_raw(h, vector, MARSHAL_TYPE_TEXT, &new_allocation_id, NULL, 0);
					if(b == NULL)
						return MARSHAL_ARC_ERROR_ALLOCATION_FAILED;			

					if(!marshal_struct_member_adds(h, allocation_type, create))
					{
						marshal_allocation_free(h, new_allocation_id);
						if(h->flags & MARSHAL_HF_STATIC_HEADER)
							return MARSHAL_ARC_ERROR_HANDLE_WRITE_PROTECTED;
						return MARSHAL_ARC_ERROR_ALLOCATION_FAILED;
					}
					allocation_data = marshal_handle_parse_allocation_find(h, allocation_id);
					allocation_data += MARSHAL_PACK_ALLOCATION_HEADER_SIZE(allocation_data);
					allocation_content_size = MARSHAL_PACK_ALLOCATION_CONTENT_SIZE_GET(allocation_data);
					struct_size += sizeof(MarshalAllocationID);
					memcpy(&allocation_data[struct_size * index + offset], &new_allocation_id, sizeof(MarshalAllocationID));
					memcpy(b, string, string_length);
					return MARSHAL_ARC_SUCCESS;

				}else
				{	
					return MARSHAL_ARC_ERROR_ALLOCATION_FAILED;
				}

			}else
				return MARSHAL_ARC_ERROR_NO_SUCH_STRUCT_MEMBER;
		}
		if(struct_size == 0 || index >= allocation_content_size / struct_size)
			return MARSHAL_ARC_ERROR_INDEX_OUT_OF_BOUNDS;

		if(allocation_type == MARSHAL_TYPE_TEXT)
		{
			allocation_data = &allocation_data[struct_size * index + offset];
			allocation_content_size = size_of_member;
		}else if(allocation_type == MARSHAL_TYPE_POINTER_TEXT || (MARSHAL_TYPE_IS_UNION(allocation_type) && marshal_union_match_test(h, allocation_type, MARSHAL_TYPE_POINTER_TEXT)))
		{
			allocation_data = &allocation_data[struct_size * index + offset];
			index = 0; 
			allocation_content_size = size_of_member;

			for(string_length = 0; string[string_length] != '\0'; string_length++);
			string_length++;
			memcpy(&allocation_id, allocation_data, sizeof(uint32));
			if(allocation_id == MARSHAL_ALLOCATION_NULL ||
				(b = marshal_handle_parse_allocation_find_typed(h, allocation_id, allocation_type)) == NULL ||
				MARSHAL_TYPE_TEXT != MARSHAL_PACK_ALLOCATION_TYPE_GET(b))
			{
				b = marshal_allocation_allocate_raw(h, string_length, MARSHAL_TYPE_TEXT, &allocation_id, NULL, 0);
				memcpy(b, string, string_length);
				memcpy(allocation_data, &allocation_id, sizeof(uint32));
				h->flags |= MARSHAL_HF_UPDATED_DATA;
				return MARSHAL_ARC_SUCCESS;
			}else
				b = marshal_allocation_reallocate(h, string_length, allocation_id, FALSE);
			memcpy(b, string, string_length);
			h->flags |= MARSHAL_HF_UPDATED_DATA;
			return MARSHAL_ARC_SUCCESS;
		}else if(!MARSHAL_TYPE_IS_ENUM(allocation_type))
			return MARSHAL_ARC_ERROR_TYPE_CAN_NOT_BE_CONVERTED;
	}
	if(allocation_type == MARSHAL_TYPE_TEXT)
	{
		for(j = 0; string[j] != '\0' && j < allocation_content_size - 1; j++)
			allocation_data[j] = ((uint8 *)string)[j];
		memset(&allocation_data[j], '\0', allocation_content_size - j);
		h->flags |= MARSHAL_HF_UPDATED_DATA;
		return MARSHAL_ARC_SUCCESS;
	}
	return MARSHAL_ARC_ERROR_ILLEGAL_TYPE;
}





MarshalAccessReturnCode marshal_member_access_read_text(MarshalHandleHeader *h, char *member_name, MarshalAllocationID allocation_id, uint32 index, char **output, char string_buffer[64])
{
	MarshalConvertParam param;
	size_t allocation_content_size, size_of_member, offset, struct_size;
	MarshalTypeID allocation_type;
	uint32 tmp;
	uint i, j, enum_slot, allocation_indirection;
	uint8 *allocation_data, *enum_buffer, *b;
	void (*convert_func)(void* read, void* write, MarshalConvertParam * param);

	if((allocation_data = marshal_handle_parse_allocation_find(h, allocation_id)) == NULL)
		return MARSHAL_ARC_ERROR_ALLOCATION_NOT_AVAILABLE;
	allocation_content_size = MARSHAL_PACK_ALLOCATION_CONTENT_SIZE_GET(allocation_data);
	allocation_type = MARSHAL_PACK_ALLOCATION_TYPE_GET(allocation_data);
	allocation_data += MARSHAL_PACK_ALLOCATION_HEADER_SIZE(allocation_data);

	if(MARSHAL_TYPE_IS_STRUCT(allocation_type))
	{
		if(!marshal_struct_member_lookup_by_name_internal(h, allocation_type, member_name, &allocation_type,
																								&size_of_member,
																								&offset,
																								&struct_size))
			return MARSHAL_ARC_ERROR_NO_SUCH_STRUCT_MEMBER;
	
		if(struct_size == 0 || index >= allocation_content_size / struct_size)
			return MARSHAL_ARC_ERROR_INDEX_OUT_OF_BOUNDS;
		allocation_data = &allocation_data[struct_size * index + offset];
		index = 0; 
		allocation_content_size = size_of_member;
		if(MARSHAL_TYPE_IS_POINTER(allocation_type))
		{
			memcpy(&allocation_id, allocation_data, sizeof(uint32));
			if(allocation_id == MARSHAL_ALLOCATION_NULL || (allocation_data = marshal_handle_parse_allocation_find_typed(h, allocation_id, allocation_type)) == NULL)
			{
				*output = "";
				return MARSHAL_ARC_SUCCESS;
			}
			allocation_content_size = MARSHAL_PACK_ALLOCATION_CONTENT_SIZE_GET(allocation_data);
			allocation_type = MARSHAL_PACK_ALLOCATION_TYPE_GET(allocation_data);
			allocation_data += MARSHAL_PACK_ALLOCATION_HEADER_SIZE(allocation_data);
		}
	}
	if(allocation_type == MARSHAL_TYPE_TEXT)
	{
		*output = allocation_data;
		return MARSHAL_ARC_SUCCESS;
	}
	if(allocation_type < MARSHAL_TYPE_END_OF_NUMBERS)
	{
		if(string_buffer == NULL)
			return MARSHAL_ARC_ERROR_NO_STRING_BUFFER;
		marshal_convert_text_from_number(string_buffer, allocation_type, allocation_data);
		*output = string_buffer;
		return MARSHAL_ARC_SUCCESS;
	}
	return MARSHAL_ARC_ERROR_ILLEGAL_TYPE;
}


char *marshal_member_access_allocate_text(MarshalHandleHeader *h, char *member_name, MarshalAllocationID allocation_id, uint32 index, size_t *return_buffer_size, MarshalAccessReturnCode *access_return_code)
{
	MarshalConvertParam param;
	size_t allocation_content_size, size_of_member, offset, struct_size, text_length, array_length;
	MarshalTypeID allocation_type;
	uint32 tmp;
	uint i, j, enum_slot, allocation_indirection;
	uint8 *allocation_data, *enum_buffer, *b;
	char *string_buffer;
	void (*convert_func)(void* read, void* write, MarshalConvertParam * param);

	if((allocation_data = marshal_handle_parse_allocation_find(h, allocation_id)) == NULL)
	{
		if(access_return_code != NULL)
			*access_return_code = MARSHAL_ARC_ERROR_ALLOCATION_NOT_AVAILABLE;
		return NULL;
	}
	allocation_content_size = MARSHAL_PACK_ALLOCATION_CONTENT_SIZE_GET(allocation_data);
	allocation_type = MARSHAL_PACK_ALLOCATION_TYPE_GET(allocation_data);
	allocation_data += MARSHAL_PACK_ALLOCATION_HEADER_SIZE(allocation_data);

	if(MARSHAL_TYPE_IS_STRUCT(allocation_type))
	{
		if(!marshal_struct_member_lookup_by_name_internal(h, allocation_type, member_name, &allocation_type,
																								&size_of_member,
																								&offset,
																								&struct_size))
		{
			if(access_return_code != NULL)
				*access_return_code = MARSHAL_ARC_ERROR_NO_SUCH_STRUCT_MEMBER;
			return NULL;
		}

	
		if(struct_size == 0 || index >= allocation_content_size / struct_size)
		{
			if(access_return_code != NULL)
				*access_return_code = MARSHAL_ARC_ERROR_INDEX_OUT_OF_BOUNDS;
			return NULL;
		}
		allocation_data = &allocation_data[struct_size * index + offset];
		index = 0; 
		allocation_content_size = size_of_member;
		if(MARSHAL_TYPE_IS_POINTER(allocation_type))
		{
			memcpy(&allocation_id, allocation_data, sizeof(uint32));
			if(allocation_id == MARSHAL_ALLOCATION_NULL || (allocation_data = marshal_handle_parse_allocation_find_typed(h, allocation_id, allocation_type)) == NULL)
			{
				*access_return_code = MARSHAL_ARC_ERROR_POINTER_NULL;
				return NULL;
			}
			allocation_content_size = MARSHAL_PACK_ALLOCATION_CONTENT_SIZE_GET(allocation_data);
			allocation_type = MARSHAL_PACK_ALLOCATION_TYPE_GET(allocation_data);
			allocation_data += MARSHAL_PACK_ALLOCATION_HEADER_SIZE(allocation_data);
		}

	}	
	array_length = allocation_content_size;
	if(allocation_type < MARSHAL_TYPE_END_OF_KNOWN)
		array_length >>= marshal_type_shift[allocation_type];
	else if(!MARSHAL_TYPE_IS_ENUM(allocation_type))
	{
		if(access_return_code != NULL)
			*access_return_code = MARSHAL_ARC_ERROR_ILLEGAL_TYPE;
		return NULL;
	}
	text_length = marshal_convert_text_length(h, allocation_data, array_length, allocation_type);
	if(text_length <= 1)
	{
		if(access_return_code != NULL)
			*access_return_code = MARSHAL_ARC_ERROR_ILLEGAL_TYPE;
		return NULL;
	}
	if(return_buffer_size != NULL)
		*return_buffer_size = text_length;
	string_buffer = malloc(text_length);
	if(string_buffer == NULL)
	{
		if(access_return_code != NULL)
			*access_return_code = MARSHAL_ARC_ERROR_ALLOCATION_FAILED;
		return NULL;
	}
	if(allocation_type == MARSHAL_TYPE_TEXT)
	{
		memcpy(string_buffer, allocation_data, --text_length);
		string_buffer[text_length] = '\0';
	}
	else
		marshal_convert_text(string_buffer, text_length, h, allocation_data, array_length, allocation_type);

	if(access_return_code != NULL)
		*access_return_code = MARSHAL_ARC_SUCCESS;
	return string_buffer;
}


MarshalAccessReturnCode marshal_member_access_enum_slot(MarshalHandleHeader *h, char *member_name, MarshalAllocationID allocation_id, uint32 index, MarshalType type, uint8 *value, boolean write, MarshalStructMember *create)
{
	MarshalConvertParam param;
	size_t allocation_content_size, size_of_member, offset, struct_size;
	MarshalTypeID allocation_type, enum_value_type;
	uint32 tmp;
	uint i, j, enum_slot, allocation_indirection;
	uint8 *allocation_data, *enum_buffer, *b;
	void (*convert_func)(void* read, void* write, MarshalConvertParam * param);

	if((allocation_data = marshal_handle_parse_allocation_find(h, allocation_id)) == NULL)
		return MARSHAL_ARC_ERROR_ALLOCATION_NOT_AVAILABLE;
	allocation_content_size = MARSHAL_PACK_ALLOCATION_CONTENT_SIZE_GET(allocation_data);
	allocation_type = MARSHAL_PACK_ALLOCATION_TYPE_GET(allocation_data);

	allocation_data += MARSHAL_PACK_ALLOCATION_HEADER_SIZE(allocation_data);
	if(write && (h->flags & MARSHAL_HF_STATIC_DATA))
	{
#ifdef MARSHAL_DEBUG
		printf("Marshal Error: Trying to write to a Handle that is write protected.\n");
#endif
		return MARSHAL_ARC_ERROR_HANDLE_WRITE_PROTECTED;
	}
	if(MARSHAL_TYPE_IS_STRUCT(allocation_type))
	{
		if(!marshal_struct_member_lookup_by_name_internal(h, allocation_type, member_name, &allocation_type,
																								&size_of_member,
																								&offset,
																								&struct_size))
		{
			if(create != NULL)
			{
				create->vector = 1;
				create->name = member_name;
				create->type = type;
				if(marshal_struct_member_adds(h, allocation_type, create))
				{
					if(write)
						return marshal_member_access_enum_slot(h, member_name, allocation_id, index, type, value, TRUE, NULL);
					return MARSHAL_ARC_SUCCESS;
				}
				if(h->flags & MARSHAL_HF_STATIC_HEADER)
					return MARSHAL_ARC_ERROR_HANDLE_WRITE_PROTECTED;
				return MARSHAL_ARC_ERROR_NO_SUCH_STRUCT_MEMBER;
			}
		
			return MARSHAL_ARC_ERROR_NO_SUCH_STRUCT_MEMBER;
		}
		if(!MARSHAL_TYPE_IS_ENUM(allocation_type))
			return MARSHAL_ARC_ERROR_ILLEGAL_TYPE;
		if(struct_size == 0 || index >= allocation_content_size / struct_size)
			return MARSHAL_ARC_ERROR_INDEX_OUT_OF_BOUNDS;
		allocation_data = &allocation_data[struct_size * index + offset];
		index = 0; 
		allocation_content_size = size_of_member;

		if((allocation_type & 2) != 0)
		{
			if(index >= allocation_content_size)
				return MARSHAL_ARC_ERROR_INDEX_OUT_OF_BOUNDS;
			if(write)
			{
				h->flags |= MARSHAL_HF_UPDATED_DATA;
				allocation_data[0] = value[0];
			}else
				value[0] = allocation_data[0];
		}
	}
	return MARSHAL_ARC_ERROR_ILLEGAL_TYPE;
}