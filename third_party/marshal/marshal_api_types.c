#include <string.h>
#include <stdlib.h>
#include <stdio.h>
#define MARSHAL_INTERNAL
#include "marshal.h"

const size_t marshal_type_size[64] = {sizeof(int8), /* MARSHAL_TYPE_INT8 */
							sizeof(int16), /* MARSHAL_TYPE_INT16 */
							sizeof(int32), /* MARSHAL_TYPE_INT32 */
							sizeof(int64), /* MARSHAL_TYPE_INT64 */
							sizeof(uint8), /* MARSHAL_TYPE_UINT8 */
							sizeof(uint16), /* MARSHAL_TYPE_UINT16 */
							sizeof(uint32), /* MARSHAL_TYPE_UINT32 */
							sizeof(uint64), /* MARSHAL_TYPE_UINT64 */
							sizeof(uint8), /* MARSHAL_TYPE_BOUND_UINT8 */
							sizeof(uint16), /* MARSHAL_TYPE_BOUND_UINT16 */
							sizeof(uint32), /* MARSHAL_TYPE_BOUND_UINT32 */
							sizeof(uint64), /* MARSHAL_TYPE_BOUND_UINT64 */
							sizeof(uint16), /* MARSHAL_TYPE_REAL16 */
							sizeof(float), /* MARSHAL_TYPE_REAL32 */
							sizeof(double), /* MARSHAL_TYPE_REAL64 */
							sizeof(char), /* MARSHAL_TYPE_BOOLEAN */
							sizeof(char), /* MARSHAL_TYPE_TEXT */
							256, /* MARSHAL_TYPE_ID */
							sizeof(uint32), /* MARSHAL_TYPE_POINTER_NUMBER */
							sizeof(uint32), /* MARSHAL_TYPE_POINTER_TEXT */
							1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1, 1};

const size_t marshal_type_alignment_minus_one[64] = {sizeof(int8) - 1, /* MARSHAL_TYPE_INT8 */
							sizeof(int16) - 1, /* MARSHAL_TYPE_INT16 */
							sizeof(int32) - 1, /* MARSHAL_TYPE_INT32 */
							sizeof(int64) - 1, /* MARSHAL_TYPE_INT64 */
							sizeof(uint8) - 1, /* MARSHAL_TYPE_UINT8 */
							sizeof(uint16) - 1, /* MARSHAL_TYPE_UINT16 */
							sizeof(uint32) - 1, /* MARSHAL_TYPE_UINT32 */
							sizeof(uint64) - 1, /* MARSHAL_TYPE_UINT64 */
							sizeof(uint8) - 1, /* MARSHAL_TYPE_BOUND_UINT8 */
							sizeof(uint16) - 1, /* MARSHAL_TYPE_BOUND_UINT16 */
							sizeof(uint32) - 1, /* MARSHAL_TYPE_BOUND_UINT32 */
							sizeof(uint64) - 1, /* MARSHAL_TYPE_BOUND_UINT64 */
							sizeof(uint16) - 1, /* MARSHAL_TYPE_REAL16 */
							sizeof(float) - 1, /* MARSHAL_TYPE_REAL32 */
							sizeof(double) - 1, /* MARSHAL_TYPE_REAL64 */
							sizeof(char) - 1, /* MARSHAL_TYPE_BOOLEAN */
							sizeof(char) - 1, /* MARSHAL_TYPE_TEXT */
							0, /* MARSHAL_TYPE_ID */
							sizeof(uint32) - 1, /* MARSHAL_TYPE_POINTER_NUMBER */
							sizeof(uint32) - 1, /* MARSHAL_TYPE_POINTER_TEXT */
							0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};


const size_t marshal_type_shift[64] = {0, /* MARSHAL_TYPE_INT8 */
							1, /* MARSHAL_TYPE_INT16 */
							2, /* MARSHAL_TYPE_INT32 */
							3, /* MARSHAL_TYPE_INT64 */
							0, /* MARSHAL_TYPE_UINT8 */
							1, /* MARSHAL_TYPE_UINT16 */
							2, /* MARSHAL_TYPE_UINT32 */
							3, /* MARSHAL_TYPE_UINT64 */
							0, /* MARSHAL_TYPE_BOUND_UINT8 */
							1, /* MARSHAL_TYPE_BOUND_UINT16 */
							2, /* MARSHAL_TYPE_BOUND_UINT32 */
							3, /* MARSHAL_TYPE_BOUND_UINT64 */
							1, /* MARSHAL_TYPE_REAL16 */
							2, /* MARSHAL_TYPE_REAL32 */
							3, /* MARSHAL_TYPE_REAL64 */
							0, /* MARSHAL_TYPE_BOOLEAN */
							0, /* MARSHAL_TYPE_TEXT */
							8, /* MARSHAL_TYPE_ID */
							2, /* MARSHAL_TYPE_POINTER_NUMBER */
							2, /* MARSHAL_TYPE_POINTER_TEXT */
							0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0};


char* marshal_type_c_names[64] = { "int8", /* MARSHAL_TYPE_INT8 */
							"int16", /* MARSHAL_TYPE_INT16 */
							"int32", /* MARSHAL_TYPE_INT32 */
							"int64", /* MARSHAL_TYPE_INT64 */
							"uint8", /* MARSHAL_TYPE_UINT8 */
							"uint16", /* MARSHAL_TYPE_UINT16 */
							"uint32", /* MARSHAL_TYPE_UINT32 */
							"uint64", /* MARSHAL_TYPE_UINT64 */
							"uint8", /* MARSHAL_TYPE_BOUND_UINT8 */
							"uint16", /* MARSHAL_TYPE_BOUND_UINT16 */
							"uint32", /* MARSHAL_TYPE_BOUND_UINT32 */
							"uint64", /* MARSHAL_TYPE_BOUND_UINT64 */
							"uint16", /* MARSHAL_TYPE_REAL16 */
							"float", /* MARSHAL_TYPE_REAL32 */
							"double", /* MARSHAL_TYPE_REAL64 */
							"boolean", /* MARSHAL_TYPE_BOOLEAN */
							"char", /* MARSHAL_TYPE_TEXT */
							"ID", /* MARSHAL_TYPE_ID */
							"void*", /* MARSHAL_TYPE_POINTER_NUMBER */
							"char*", /* MARSHAL_TYPE_POINTER_TEXT */
							"Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown"};

char* marshal_type_names[64] = { "int8", /* MARSHAL_TYPE_INT8 */
							"int16", /* MARSHAL_TYPE_INT16 */
							"int32", /* MARSHAL_TYPE_INT32 */
							"int64", /* MARSHAL_TYPE_INT64 */
							"uint8", /* MARSHAL_TYPE_UINT8 */
							"uint16", /* MARSHAL_TYPE_UINT16 */
							"uint32", /* MARSHAL_TYPE_UINT32 */
							"uint64", /* MARSHAL_TYPE_UINT64 */
							"bound8", /* MARSHAL_TYPE_BOUND_UINT8 */
							"bound16", /* MARSHAL_TYPE_BOUND_UINT16 */
							"bound32", /* MARSHAL_TYPE_BOUND_UINT32 */
							"bound64", /* MARSHAL_TYPE_BOUND_UINT64 */
							"float16", /* MARSHAL_TYPE_REAL16 */
							"float32", /* MARSHAL_TYPE_REAL32 */
							"float64", /* MARSHAL_TYPE_REAL64 */
							"boolean", /* MARSHAL_TYPE_BOOLEAN */
							"text", /* MARSHAL_TYPE_TEXT */
							"ID", /* MARSHAL_TYPE_ID */
							"number pointer", /* MARSHAL_TYPE_POINTER_NUMBER */
							"text pointer", /* MARSHAL_TYPE_POINTER_TEXT */
							"Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown", "Unknown"};



char* marshal_type_enum_names[MARSHAL_TYPE_END_OF_KNOWN] = { "MARSHAL_TYPE_INT8", /* MARSHAL_TYPE_INT8 */
							"MARSHAL_TYPE_INT16", /* MARSHAL_TYPE_INT16 */
							"MARSHAL_TYPE_INT32", /* MARSHAL_TYPE_INT32 */
							"MARSHAL_TYPE_INT64", /* MARSHAL_TYPE_INT64 */
							"MARSHAL_TYPE_UINT8", /* MARSHAL_TYPE_UINT8 */
							"MARSHAL_TYPE_UINT16", /* MARSHAL_TYPE_UINT16 */
							"MARSHAL_TYPE_UINT32", /* MARSHAL_TYPE_UINT32 */
							"MARSHAL_TYPE_UINT64", /* MARSHAL_TYPE_UINT64 */
							"MARSHAL_TYPE_BOUND_UINT8", /* MARSHAL_TYPE_BOUND_UINT8 */
							"MARSHAL_TYPE_BOUND_UINT16", /* MARSHAL_TYPE_BOUND_UINT16 */
							"MARSHAL_TYPE_BOUND_UINT32", /* MARSHAL_TYPE_BOUND_UINT32 */
							"MARSHAL_TYPE_BOUND_UINT64", /* MARSHAL_TYPE_BOUND_UINT64 */
							"MARSHAL_TYPE_REAL16", /* MARSHAL_TYPE_REAL16 */
							"MARSHAL_TYPE_REAL32", /* MARSHAL_TYPE_REAL32 */
							"MARSHAL_TYPE_REAL64", /* MARSHAL_TYPE_REAL64 */
							"MARSHAL_TYPE_BOOLEAN", /* MARSHAL_TYPE_BOOLEAN */
							"MARSHAL_TYPE_TEXT", /* MARSHAL_TYPE_TEXT */
							"MARSHAL_TYPE_ID", /* MARSHAL_TYPE_ID */
							"MARSHAL_TYPE_POINTER_NUMBER", /* MARSHAL_TYPE_POINTER_NUMBER */
							"MARSHAL_TYPE_POINTER_TEXT"}; /* MARSHAL_TYPE_POINTER_TEXT */


size_t marshal_type_sizeof(MarshalHandleHeader *h, MarshalTypeID id)
{
	uint8 *struct_pointer;
	uint block;
	if(id < MARSHAL_TYPE_CUSTOM_ID_START)
	{
		if(id < MARSHAL_TYPE_END_OF_KNOWN)
			return marshal_type_size[id];
#ifdef MARSHAL_DEBUG
		printf("Marshal Error: marshal_type_sizeof with unkown base type\n");
#endif
		return 0;
	}
	
	if(MARSHAL_TYPE_IS_STRUCT(id))
	{
		struct_pointer = marshal_handle_parse_struct_find(h, id);
		if(struct_pointer == NULL)
		{
#ifdef MARSHAL_DEBUG
			printf("Marshal Error: marshal_type_sizeof with unkown struct type\n");
#endif		
			return 0;
		}
		return marshal_struct_unpack_sizeof(struct_pointer);
	}
#ifdef MARSHAL_DEBUG
	{
		size_t size;	
		if(MARSHAL_TYPE_IS_ENUM_ORDERD(id))
			if(marshal_handle_memory_find(h, MARSHAL_BT_ENUM_ORDERD, 0, &size) == NULL)
				printf("Marshal Error: marshal_type_sizeof with unkown orderd enum type\n");
		if(MARSHAL_TYPE_IS_ENUM_UNORDERD(id))
			if(marshal_handle_memory_find(h, MARSHAL_BT_ENUM_UNORDERD, 0, &size) == NULL)
				printf("Marshal Error: marshal_type_sizeof with unkown orderd enum type\n");
	}
#endif
	return 1;
}

char *marshal_type_name(MarshalHandleHeader *h, MarshalTypeID type)
{
	uint8 *buffer;
	if(type < MARSHAL_TYPE_END_OF_KNOWN)
		return marshal_type_c_names[type];
	if(type >= MARSHAL_TYPE_CUSTOM_ID_START)
	{
		switch(type & 3)
		{
			case MARSHAL_TYPE_CUSTOM_ID_OFFSET_STRUCT :
				if((buffer = marshal_handle_parse_struct_find(h, type)) != NULL)
					return &buffer[MARSHAL_STRUCT_NAME_OFFSET];
			break;
			case MARSHAL_TYPE_CUSTOM_ID_OFFSET_UNION :
				if((buffer = marshal_handle_parse_union_find(h, type)) != NULL)
					return marshal_pack_union_unpack_name(buffer);
			break;
			case MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD :
				if((buffer = marshal_handle_parse_enum_find(h, type)) != NULL)
					return MARSHAL_PACK_ENUM_ORDERD_NAME_GET(buffer);
			break;
			case MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD :
				if((buffer = marshal_handle_parse_enum_find(h, type)) != NULL)
					return MARSHAL_PACK_ENUM_UNORDERD_NAME_GET(buffer);
			break;
		}
	}
	return "NoName";
}

typedef struct{
	char *name;
	MarshalTypeID type_id;
}MarashalTypeFromNameParam;

MarshalParseFuncOutput marshal_type_from_name_struct_test(uint8 *data, size_t *add, void *user)
{
	char *name, *n;
	uint i;
	n = data + MARSHAL_STRUCT_NAME_OFFSET;
	name = ((MarashalTypeFromNameParam *)user)->name;
	for(i = 0; name[i] == n[i]; i++)
	{
		if(name[i] == '\0')
		{
			((MarashalTypeFromNameParam *)user)->type_id = MARSHAL_PACK_STRUCT_TYPE_ID_GET(data);
			((MarashalTypeFromNameParam *)user)->name = NULL;
			return MARSHAL_P_NONE_AND_STOP;
		}
	}
	*add = MARSHAL_PACK_STRUCT_SIZE_GET(data);
	return MARSHAL_P_NONE;
}

MarshalParseFuncOutput marshal_type_from_name_enum_orderd_test(uint8 *data, size_t *add, void *user)
{
	char *name, *n;
	uint i;
	n = MARSHAL_PACK_ENUM_ORDERD_NAME_GET(data);
	name = ((MarashalTypeFromNameParam *)user)->name;
	for(i = 0; name[i] == n[i]; i++)
	{
		if(name[i] == '\0')
		{
			((MarashalTypeFromNameParam *)user)->type_id = MARSHAL_PACK_ENUM_TYPE_ID_GET(data);
			((MarashalTypeFromNameParam *)user)->name = NULL;
			return MARSHAL_P_NONE_AND_STOP;
		}
	}
	*add = MARSHAL_PACK_ENUM_SIZE_GET(data);
	return MARSHAL_P_NONE;
}

MarshalParseFuncOutput marshal_type_from_name_enum_unorderd_test(uint8 *data, size_t *add, void *user)
{
	char *name, *n;
	uint i;
	n = MARSHAL_PACK_ENUM_UNORDERD_NAME_GET(data);
	name = ((MarashalTypeFromNameParam *)user)->name;
	for(i = 0; name[i] == n[i]; i++)
	{
		if(name[i] == '\0')
		{
			((MarashalTypeFromNameParam *)user)->type_id = MARSHAL_PACK_ENUM_TYPE_ID_GET(data);
			((MarashalTypeFromNameParam *)user)->name = NULL;
			return MARSHAL_P_NONE_AND_STOP;
		}
	}
	*add = MARSHAL_PACK_ENUM_SIZE_GET(data);
	return MARSHAL_P_NONE;
}

MarshalTypeID marshal_type_from_name(MarshalHandleHeader *h, char *name)
{
	MarashalTypeFromNameParam param;
	param.name = name;
	marshal_handle_parse_erase_all(h, MARSHAL_BT_STRUCT, marshal_type_from_name_struct_test, &param);
	if(param.name == NULL)
		return param.type_id;
	marshal_handle_parse_erase_all(h, MARSHAL_BT_ENUM_ORDERD, marshal_type_from_name_enum_orderd_test, &param);
	if(param.name == NULL)
		return param.type_id;
	marshal_handle_parse_erase_all(h, MARSHAL_BT_ENUM_UNORDERD, marshal_type_from_name_enum_unorderd_test, &param);
	if(param.name == NULL)
		return param.type_id;
	if(h->memory_layout)
	{
		marshal_handle_parse_erase_all(h, MARSHAL_BT_UNION, marshal_type_from_name_struct_test, &param);
		if(param.name == NULL)
			return param.type_id;
	}
	return ~0;
}
