
#include <string.h>
#include "forge.h"
#define MARSHAL_INTERNAL
#include "marshal.h"

int marshal_verify(uint8 *data, size_t size, size_t starts[MARSHAL_BT_COUNT], MarshalTypeID max_handle_id[MARSHAL_BT_END_OF_HEADER + 1], uint32 *pointer_highest, MarshalVerificationLevel verify)
{
	boolean silent;
	size_t add, progress;
	uint32 p;
	MarshalTypeID type;
	
	*pointer_highest = MARSHAL_ALLOCATION_NULL;
	max_handle_id[MARSHAL_BT_STRUCT] = MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_STRUCT - MARSHAL_TYPE_CUSTOM_ID_GAP;
	max_handle_id[MARSHAL_BT_UNION] = MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_UNION - MARSHAL_TYPE_CUSTOM_ID_GAP;
	max_handle_id[MARSHAL_BT_ENUM_ORDERD] = MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD - MARSHAL_TYPE_CUSTOM_ID_GAP;
	max_handle_id[MARSHAL_BT_ENUM_UNORDERD] = MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD - MARSHAL_TYPE_CUSTOM_ID_GAP;
	starts[MARSHAL_BT_STRUCT] = 0;
	if(verify == MARSHAL_VL_NONE)
	{
		for(progress = 0; size > progress && (*data & 7) == MARSHAL_BT_STRUCT; progress += add)
		{
			add = MARSHAL_PACK_STRUCT_SIZE_GET(data);
			type = MARSHAL_PACK_STRUCT_TYPE_ID_GET(data);
			if(type > max_handle_id[MARSHAL_BT_STRUCT])
				max_handle_id[MARSHAL_BT_STRUCT] = type;
			data += add;
		}
		starts[MARSHAL_BT_UNION] = progress;
		for(; size > progress && (*data & 7) == MARSHAL_BT_UNION; progress += add)
		{
			add = MARSHAL_PACK_UNION_SIZE_GET(data);
			type = MARSHAL_PACK_UNION_TYPE_ID_GET(data);
			if(type > max_handle_id[MARSHAL_BT_UNION])
				max_handle_id[MARSHAL_BT_UNION] = type;
			data += add;
		}
		starts[MARSHAL_BT_ENUM_ORDERD] = progress;
		for(; size > progress && (*data & 7) == MARSHAL_BT_ENUM_ORDERD; progress += add)
		{
			add = MARSHAL_PACK_ENUM_SIZE_GET(data);
			type = MARSHAL_PACK_ENUM_TYPE_ID_GET(data);
			if(type > max_handle_id[MARSHAL_BT_ENUM_ORDERD])
				max_handle_id[MARSHAL_BT_ENUM_ORDERD] = type;
			data += add;
		}
		starts[MARSHAL_BT_ENUM_UNORDERD] = progress;
		for(; size > progress && (*data & 7) == MARSHAL_BT_ENUM_UNORDERD; progress += add)
		{
			add = MARSHAL_PACK_ENUM_SIZE_GET(data);
			type = MARSHAL_PACK_ENUM_TYPE_ID_GET(data);
			if(type > max_handle_id[MARSHAL_BT_ENUM_UNORDERD])
				max_handle_id[MARSHAL_BT_ENUM_UNORDERD] = type;
			data += add;
		}
		starts[MARSHAL_BT_ALLOCATION] = progress;
		return TRUE;
	}
	silent = verify == MARSHAL_VL_VERIFY_SILENT;

	for(progress = 0; size > progress && (*data & 7) == MARSHAL_BT_STRUCT; progress += add)
	{
		add = marshal_struct_validate(data, size, silent);
		if(add == 0)
			return FALSE;
		type = MARSHAL_PACK_STRUCT_TYPE_ID_GET(data);
		if(type > max_handle_id[MARSHAL_BT_STRUCT])
			max_handle_id[MARSHAL_BT_STRUCT] = type;
		data += add;
	}
	starts[MARSHAL_BT_UNION] = progress;
	for(; size > progress && (*data & 7) == MARSHAL_BT_UNION; progress += add)
	{
		add = marshal_union_validate(data, size, silent);
		if(add == 0)
			return FALSE;
		type = MARSHAL_PACK_UNION_TYPE_ID_GET(data);
		if(type > max_handle_id[MARSHAL_BT_UNION])
			max_handle_id[MARSHAL_BT_UNION] = type;
		data += add;
	}
	starts[MARSHAL_BT_ENUM_ORDERD] = progress;
	for(; size > progress && (*data & 7) == MARSHAL_BT_ENUM_ORDERD; progress += add)
	{
		add = marshal_pack_enum_validate(data, size, silent);
		if(add == 0)
			return FALSE;
		type = MARSHAL_PACK_ENUM_TYPE_ID_GET(data);
		if(type > max_handle_id[MARSHAL_BT_ENUM_ORDERD])
			max_handle_id[MARSHAL_BT_ENUM_ORDERD] = type;
		data += add;
	}
	if((*data & 7) < MARSHAL_BT_ENUM_ORDERD)
	{
		if(!silent)
			printf("MARSHAL Error: Blocks stored out of order.\n");
		return FALSE;
	}
	starts[MARSHAL_BT_ENUM_UNORDERD] = progress;
	for(; size > progress && (*data & 7) == MARSHAL_BT_ENUM_UNORDERD; progress += add)
	{
		add = marshal_pack_enum_validate(data, size, silent);
		if(add == 0)
			return FALSE;
		type = MARSHAL_PACK_ENUM_TYPE_ID_GET(data);
		if(type > max_handle_id[MARSHAL_BT_ENUM_UNORDERD])
			max_handle_id[MARSHAL_BT_ENUM_UNORDERD] = type;
		data += add;
	}
	if((*data & 7) < MARSHAL_BT_ENUM_UNORDERD)
	{
		if(!silent)
			printf("MARSHAL Error: Blocks stored out of order.\n");
		return FALSE;
	}
	starts[MARSHAL_BT_ALLOCATION] = progress; // FIX ME!
	for(; size > progress && (*data & 7) == MARSHAL_BT_ALLOCATION; progress += add)
	{
		add = marshal_pack_allocation_validate(data, size - progress, silent);
		if(add == 0)
			return FALSE;
		p = MARSHAL_PACK_ALLOCATION_ID_GET(data);
		if(p > *pointer_highest)
			*pointer_highest = p;
		data += add;
	}
	return TRUE;
}

uint32 marshal_validate_pointer_get(uint8 *data, size_t size)
{
	uint32 p, best = MARSHAL_ALLOCATION_NULL;
	size_t add;
	do {
		p = MARSHAL_PACK_ALLOCATION_ID_GET(data);
		if(p > best)
			best = p;
		add = MARSHAL_PACK_ALLOCATION_UNPACK_SIZE_GET(data);
		data += add;
		size -= add;
	} while(size != 0);
	return best;
}