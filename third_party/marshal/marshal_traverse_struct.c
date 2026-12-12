
#include <string.h>
#include "forge.h"
#define MARSHAL_INTERNAL
#include "marshal.h"

#ifdef DEPRICATED

typedef struct{
	MarshalStructMember *members;
	MarshalStruct *output;
	uint counter;
	uint target;
	uint start;
	uint end;
}MarshalTraverseStructParam;

MarshalParseFuncCommand marshal_traverse_struct_header_end_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	return MARSHAL_PFC_DONE;
}

MarshalParseFuncCommand marshal_traverse_struct_member_extract_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	MarshalStruct *structure;
	MarshalStructMember *member;
	structure = ((MarshalTraverseStructParam *)user)->output;
	if(((MarshalTraverseStructParam *)user)->start > structure->member_count)
	{
		structure->member_count++;
		return MARSHAL_PFC_KEEP_GOING;
	}
	member = &((MarshalTraverseStructParam *)user)->members[structure->member_count++ - ((MarshalTraverseStructParam *)user)->start];
	member->type = marshal_member_storage_type(buffer);
	member->unit = marshal_member_unit_type(buffer);
	member->indirection = marshal_member_indirection(buffer);
	member->vector = marshal_member_vector(buffer);
	member->name = marshal_member_name_old(buffer);
	member->comment = marshal_member_comment(buffer);
	if(member->indirection)
		structure->size_of += marshal_type_size[MARSHAL_TYPE_POINTER_NUMBER];
	else
		structure->size_of += marshal_type_size[member->type];
	if(structure->member_count < ((MarshalTraverseStructParam *)user)->end)
		return MARSHAL_PFC_KEEP_GOING;
	else
		return MARSHAL_PFC_DONE;
}

MarshalParseFuncCommand marshal_traverse_struct_header_extract_func(uint8 *buffer, MarshaParseParams *params, size_t size, size_t *new_size, void *user)
{
	if(((MarshalTraverseStructParam *)user)->counter++ == ((MarshalTraverseStructParam *)user)->target)
	{
		((MarshalTraverseStructParam *)user)->output->name = marshal_struct_name(buffer);
		((MarshalTraverseStructParam *)user)->counter = 0xFFFFFFFF;
		params->test_func[MARSHAL_BTO_STRUCT_MEMBER] = marshal_traverse_struct_member_extract_func;
		params->test_func[MARSHAL_BTO_STRUCT_HEADER] = marshal_traverse_struct_header_end_func;
		params->test_func[MARSHAL_BTO_ENUM_ORDERD] = marshal_traverse_struct_header_end_func;
		params->test_func[MARSHAL_BTO_ENUM_UNORDERD] = marshal_traverse_struct_header_end_func;
	}
	return MARSHAL_PFC_KEEP_GOING;
}


boolean marshal_traverse_struct_get(MarshalHandleHeader *h, MarshalStruct *output, uint id)
{ 
	MarshalTraverseStructParam param;
	MarshaParseParams parse_params;
	param.counter = 0;
	param.target = id;
	param.output = output;
	param.members = output->members;
	param.start = 0;
	param.end = 256;
	output->member_count = 0;
	output->size_of = 0;
	parse_params.test_func[MARSHAL_BTO_STRUCT_HEADER] = marshal_traverse_struct_header_extract_func;
	parse_params.test_func[MARSHAL_BTO_STRUCT_MEMBER] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_ORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_UNORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ALLOCATION] = marshal_traverse_struct_header_end_func;
	parse_params.test_func[MARSHAL_BTO_RESERVED_1] = marshal_traverse_struct_header_end_func;
	parse_params.test_func[MARSHAL_BTO_RESERVED_2] = marshal_traverse_struct_header_end_func;
	parse_params.test_func[MARSHAL_BTO_RESERVED_3] = marshal_traverse_struct_header_end_func;
	parse_params.test_func[MARSHAL_BTO_END_OF_RECORD] = marshal_traverse_struct_header_end_func;
	marshal_handle_parse3(h, 0, 0, &parse_params, &param);
	return param.counter == 0xFFFFFFFF;
}

uint marshal_traverse_struct_progressive_get(MarshalHandleHeader *h, MarshalStructMember *output, uint output_buffer, char **name, uint id, uint param_start)
{ 
	MarshalStruct structure;
	MarshalTraverseStructParam param;
	MarshaParseParams parse_params;
	param.counter = 0;
	param.target = id;
	param.output = &structure;
	param.members = output;
	param.start = param_start;
	param.end = param_start + output_buffer;
	structure.member_count = 0;
	structure.size_of = 0;
	parse_params.test_func[MARSHAL_BTO_STRUCT_HEADER] = marshal_traverse_struct_header_extract_func;
	parse_params.test_func[MARSHAL_BTO_STRUCT_MEMBER] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_ORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ENUM_UNORDERD] = NULL;
	parse_params.test_func[MARSHAL_BTO_ALLOCATION] = marshal_traverse_struct_header_end_func;
	parse_params.test_func[MARSHAL_BTO_RESERVED_1] = marshal_traverse_struct_header_end_func;
	parse_params.test_func[MARSHAL_BTO_RESERVED_2] = marshal_traverse_struct_header_end_func;
	parse_params.test_func[MARSHAL_BTO_RESERVED_3] = marshal_traverse_struct_header_end_func;
	parse_params.test_func[MARSHAL_BTO_END_OF_RECORD] = marshal_traverse_struct_header_end_func;
	marshal_handle_parse3(h, 0, 0, &parse_params, &param);
	if(param.counter == 0xFFFFFFFF)
	{
		if(name != NULL)
			*name = structure.name;
		return structure.member_count - param_start;
	}
	return ~0;
}

#endif