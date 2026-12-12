
#include <string.h>
#include "forge.h"
#include "marshal.h"
#include "marshal_transform_internal.h"

boolean marshal_transform_allocate_defer(MarshalHandleHeader *handle, uint8 *input_pointer, MarshalAllocationID input_id, uint8 **output_pointer, MarshalAllocationID *allocation_id, MarshalTypeID type, uint32 identifyer, size_t elements, size_t size_of, MarshalTransformAllocation **allocation_list, uint *allocation_list_length)
{
	MarshalTransformAllocation *a;
	MarshalTransformAllocation *al;
	uint i, count, limit;
	count = *allocation_list_length;
	a = *allocation_list;
	for(i = 0; i < count; i++)
	{
		if(0 == memcmp(&input_pointer, &a->pointer_from, sizeof(void *)))
		{
			if(a->identifyer == identifyer)
			{
				*output_pointer = a->pointer_to;
				if(allocation_id != NULL)
					*allocation_id = a->allocation_id;
				return FALSE;
			}
		}
		a++;
	}
	limit = 1024;
	while(count > limit)
		limit <<= 2;
	if(count == limit)
	{
		if(count == 1024)
		{
			al = malloc((sizeof * *allocation_list) * (count << 2));
			memcpy(*allocation_list, a, (sizeof *a) * 1024);
		}else
			al = realloc(*allocation_list, (sizeof * *allocation_list) * (count << 2));
		if(al == NULL)
		{
			*output_pointer = NULL;
			*allocation_id = 0;
			return FALSE;
		}
		if(count == 1024)
			memcpy(al, allocation_list, (sizeof *al) * 1024);
		*allocation_list = al;
	}
	a = &(*allocation_list)[count];
	if(elements > 13)
		elements += 0;
	a->array = elements;
	a->identifyer = identifyer;
	a->pointer_from = input_pointer;
	if(handle == NULL)
	{
		a->pointer_to = calloc(elements, size_of);
		*output_pointer = a->pointer_to;
	}else
	{
		a->pointer_to = *output_pointer = marshal_allocation_allocate_raw(handle, elements * size_of, type, allocation_id, NULL, 0);
		if(a->pointer_to != NULL)
			memset(a->pointer_to, 0, elements * size_of);
		a->allocation_id = *allocation_id;
	}
	(*allocation_list_length) = count + 1;
	return TRUE;
}

