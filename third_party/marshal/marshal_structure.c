#include <string.h>
#include "forge.h"
#define MARSHAL_INTERNAL
#include "marshal.h"

#ifdef DEPRICATED

extern MarshalTypeID marshal_allocation_type(uint8 *buffer);
extern size_t marshal_allocation_content_sizeof(uint8 *buffer);
extern uint8 *marshal_allocation_content(uint8 *buffer);
extern size_t marshal_allocation_size(uint8 *buffer, size_t content_size);
extern uint8 *marshal_allocation_write(uint8 *buffer, size_t content_size, uint type, uint32 allocation_id);

typedef struct{
	char *struct_name;
	uint32 array;
	uint32 type;
	size_t size;
	uint struct_counter;
	uint allocation_id;
}MarshalAllocationCreateParam;


/* structure */

MarshalParseFuncCommand marshal_struct_create_struct_parse_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	char *s, *struct_name;
	uint i;
	s = ((MarshalAllocationCreateParam *)user)->struct_name;
	struct_name = marshal_struct_name(buffer);
	for(i = 0; struct_name[i] == s[i] && s[i] != 0; i++);
	if(struct_name[i] == s[i])
	{
		((MarshalAllocationCreateParam *)user)->struct_counter = ~0;
		return MARSHAL_PFC_DONE;
	}
	((MarshalAllocationCreateParam *)user)->struct_counter++;
}


MarshalParseFuncCommand marshal_create_end_parse_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	*new_size = ((MarshalAllocationCreateParam *)user)->size;
	return MARSHAL_PFC_INSERT_BEFORE;
}

size_t marshal_struct_create_write_func(uint8 *buffer, uint8 *prev_buffer, void *user)
{
	return marshal_struct_pack_old(buffer, ((MarshalAllocationCreateParam *)user)->struct_name);
}

MarshalTypeID marshal_struct_create(MarshalHandleHeader *h, char *struct_name)
{
	MarshalAllocationCreateParam param;
	MarshaParseParams parse_params;
	uint i;
	param.allocation_id = 1;
	param.struct_counter = 0;
	param.size = 0;
	param.array = 1;
	param.struct_name = struct_name;
	parse_params.test_func[MARSHAL_BTO_STRUCT_HEADER] = marshal_struct_create_struct_parse_func;
	parse_params.test_func[MARSHAL_BTO_STRUCT_MEMBER] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_ORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_UNORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ALLOCATION] = marshal_create_end_parse_func;
	parse_params.test_func[MARSHAL_BTO_RESERVED_1] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_2] = NULL;
	parse_params.test_func[MARSHAL_BTO_RESERVED_3] = NULL;
	parse_params.test_func[MARSHAL_BTO_END_OF_RECORD] = marshal_create_end_parse_func;
	parse_params.write_func = marshal_struct_create_write_func;
	marshal_handle_parse3(h, 0, 0, &parse_params, &param);
	if(param.struct_counter == ~0)
		return FALSE;
	param.struct_counter = MARSHAL_TYPE_CUSTOM_ID_START + (param.struct_counter * MARSHAL_TYPE_CUSTOM_ID_GAP) + MARSHAL_TYPE_CUSTOM_ID_OFFSET_STRUCT;
//	if(param.struct_counter == MARSHAL_TYPE_ROOT_STRUCT)
//		marshal_allocation_create(h, MARSHAL_TYPE_ROOT_STRUCT, 0, NULL);
	return param.struct_counter;
}


#endif