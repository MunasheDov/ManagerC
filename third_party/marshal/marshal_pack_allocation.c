
#include <string.h>
#include "forge.h"
#define MARSHAL_INTERNAL
#include "marshal.h"




uint8 *marshal_pack_allocation_pack(uint8 *buffer, size_t content_size, MarshalTypeID type, MarshalAllocationID allocation_id, uint32 *dimensions, uint dimensions_count)
{
	uint i;
	buffer[MARSHAL_PAO_HEADER] = (uint8)(MARSHAL_BT_ALLOCATION | ((dimensions_count & 7) << 5));
	buffer[MARSHAL_PAO_TYPE_LOW] = (uint8)(type & 0xFF);
	buffer[MARSHAL_PAO_TYPE_HIGH] = (uint8)((type >> 8) & 0xFF);
	buffer[MARSHAL_PAO_SIZE_START + 0] = (uint8)(content_size & 0xFF);
	buffer[MARSHAL_PAO_SIZE_START + 1] = (uint8)((content_size >> 8) & 0xFF);
	buffer[MARSHAL_PAO_SIZE_START + 2] = (uint8)((content_size >> 16) & 0xFF);
	buffer[MARSHAL_PAO_SIZE_START + 3] = (uint8)((content_size >> 24) & 0xFF);
	buffer[MARSHAL_PAO_SIZE_START + 4] = (uint8)((content_size >> 32) & 0xFF);
	buffer[MARSHAL_PAO_ALLOCATION_ID_START + 0] = (uint8)(allocation_id & 0xFF);
	buffer[MARSHAL_PAO_ALLOCATION_ID_START + 1] = (uint8)((allocation_id >> 8) & 0xFF);
	buffer[MARSHAL_PAO_ALLOCATION_ID_START + 2] = (uint8)((allocation_id >> 16) & 0xFF);
	buffer[MARSHAL_PAO_ALLOCATION_ID_START + 3] = (uint8)((allocation_id >> 24) & 0xFF);
	buffer = &buffer[MARSHAL_PAO_DIM_START];
	for(i = 0; i < dimensions_count; i++)
	{
		*buffer++ = (uint8)(*dimensions & 0xFF);
		*buffer++ = (uint8)((*dimensions >> 8) & 0xFF);
		*buffer++ = (uint8)((*dimensions >> 16) & 0xFF);
		*buffer++ = (uint8)((*dimensions >> 24) & 0xFF);
		dimensions++;
	}
	return buffer;
}

void marshal_pack_allocation_pack_size_only(uint8 *buffer, size_t content_size)
{
	buffer[MARSHAL_PAO_SIZE_START + 0] = (uint8)(content_size & 0xFF);
	buffer[MARSHAL_PAO_SIZE_START + 1] = (uint8)((content_size >> 8) & 0xFF);
	buffer[MARSHAL_PAO_SIZE_START + 2] = (uint8)((content_size >> 16) & 0xFF);
	buffer[MARSHAL_PAO_SIZE_START + 3] = (uint8)((content_size >> 24) & 0xFF);
	buffer[MARSHAL_PAO_SIZE_START + 4] = (uint8)((content_size >> 32) & 0xFF);
}




uint8 *marshal_pack_allocation_unpack(uint8 *buffer, size_t *content_size, MarshalTypeID *type, MarshalAllocationID *allocation_id, uint32 dimensions[MARSHAL_LIMIT_ALLOCATION_DIMENSIONS_FOLD_MAX], uint *dimensions_count)
{
	uint i, count;

	*type = (uint)buffer[MARSHAL_PAO_TYPE_LOW] | ((uint)buffer[MARSHAL_PAO_TYPE_HIGH] << 8);
	*content_size = ((uint64)buffer[MARSHAL_PAO_SIZE_START + 0]) |
					(((uint64)buffer[MARSHAL_PAO_SIZE_START + 1]) << 8) |
					(((uint64)buffer[MARSHAL_PAO_SIZE_START + 2]) << 16) |
					(((uint64)buffer[MARSHAL_PAO_SIZE_START + 3]) << 24) |
					(((uint64)buffer[MARSHAL_PAO_SIZE_START + 4]) << 32);
	*allocation_id = ((MarshalAllocationID)buffer[MARSHAL_PAO_ALLOCATION_ID_START + 0]) |
					(((MarshalAllocationID)buffer[MARSHAL_PAO_ALLOCATION_ID_START + 1]) << 8) |
					(((MarshalAllocationID)buffer[MARSHAL_PAO_ALLOCATION_ID_START + 2]) << 16) |
					(((MarshalAllocationID)buffer[MARSHAL_PAO_ALLOCATION_ID_START + 3]) << 24);
	if(dimensions)
	{
		count = ((*buffer >> 5) & 7);
		buffer = &buffer[MARSHAL_PAO_DIM_START];
		*dimensions_count = count;
		for(i = 0; i < count; i++)
		{
			*dimensions = ((uint64)buffer[0]) |
							(((uint64)buffer[1]) << 8) |
							(((uint64)buffer[2]) << 16) |
							(((uint64)buffer[3]) << 24);
			*buffer += 4;
			dimensions++;
		}
		return buffer;
	}

	return &buffer[MARSHAL_PAO_DIM_START + (((buffer)[0] >> 5) & 7)];
}

size_t marshal_pack_allocation_validate(uint8 *buffer, size_t size, boolean silent)
{
	size_t content_size;
	MarshalTypeID type;


	if(size < MARSHAL_PAO_DIM_START)
	{
		if(!silent)
			printf("MARSHAL Error: Not enough memory to store header of allocation.\n");
		return 0;
	}
	content_size = MARSHAL_PACK_ALLOCATION_CONTENT_SIZE_GET(buffer);
	if(MARSHAL_PACK_ALLOCATION_PACK_SIZE_GET(content_size, (((buffer)[0] >> 5) & 7)) > size)
	{
		if(!silent)
			printf("MARSHAL Error: Not enough memory to store content of allocation.\n");
		return 0;
	}

	type = (uint)buffer[1] | ((uint)buffer[2] << 8);
	if(!MARSHAL_TYPE_IS_VALID_ALLOCATION_TYPE(type))
	{
		if(!silent)
			printf("MARSHAL Error: Invalid type.\n");
		return 0;
	}

	if(type < MARSHAL_TYPE_END_OF_KNOWN)
	{
		if(!(content_size & (marshal_type_size[type] - 1)))
		{
			if(!silent)
				printf("MARSHAL Error: Allocation stores pointers but the content_size isnt an even number of types.\n");
			return 0;
		}
	}
	return MARSHAL_PACK_ALLOCATION_PACK_SIZE_GET(content_size, (((buffer)[0] >> 5) & 7));
}