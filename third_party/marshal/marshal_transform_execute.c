
#include <string.h>
#include "forge.h"
#include "marshal.h"
#include "marshal_transform_internal.h"


uint32 mararshal_transform_execute_instruction_size_table[MARSHAL_OP_DYNAMIC_START] = {
	1, // MARSHAL_OP_END
	1 + sizeof(uint16) + sizeof(uint16) + sizeof(uint32) + sizeof(size_t) + sizeof(size_t), // MARSHAL_OP_START
	1 + sizeof(uint32), // MARSHAL_OP_FROM_OFFSET32
	1 + sizeof(uint32), // MARSHAL_OP_TO_OFFSET32
	1, // MARSHAL_OP_FROM_INDIRECT_POINTER
	1, // MARSHAL_OP_FROM_INDIRECT_MARSHAL_NUMBERS
	1 + sizeof(uint16) + sizeof(uint32), // MARSHAL_OP_FROM_INDIRECT_MARSHAL_TYPED
	1 + sizeof(uint32), // MARSHAL_OP_ALLOCATE_MEMORY
	1 + sizeof(uint16) + sizeof(uint16) + sizeof(uint32), // MARSHAL_OP_ALLOCATE_MEMORY_DEFER
	1 + sizeof(uint32) + sizeof(uint32), // MARSHAL_OP_ALLOCATE_MEMORY_STRUCT_DEFER
	1 + sizeof(uint16) + sizeof(uint16) + sizeof(uint32), // MARSHAL_OP_ALLOCATE_MARSHAL
	1 + sizeof(uint16) + sizeof(uint16) + sizeof(uint32), // MARSHAL_OP_ALLOCATE_MARSHAL_DEFER
	1 + sizeof(uint32) + sizeof(uint32) + sizeof(uint32), // MARSHAL_OP_ALLOCATE_MARSHAL_STRUCT_DEFER
	1 + sizeof(uint32), // MARSHAL_OP_SIZE_SET
	1 + sizeof(uint32), // MARSHAL_OP_SIZE_CLAMP
	1, // MARSHAL_OP_SIZE_STRING 
	1 + sizeof(uint16), // MARSHAL_OP_SIZE_STRING_CONVERT
	1 + sizeof(uint32), // MARSHAL_OP_ALLOC_SET 
	1 + 1 + sizeof(uint32), // 	MARSHAL_OP_DIMENSION_SET
	1 + sizeof(int32), // MARSHAL_OP_SIZE_LOOKUP
	1 + sizeof(int32) + sizeof(uint64), // MARSHAL_OP_SIZE_LOOKUP_ADD
	1 + sizeof(int32) + sizeof(uint64), // MARSHAL_OP_SIZE_LOOKUP_SUBTRACT
	1 + sizeof(int32) + sizeof(uint64), // MARSHAL_OP_SIZE_LOOKUP_MULT
	1 + sizeof(int32) + sizeof(uint64) + sizeof(uint64), // MARSHAL_OP_SIZE_LOOKUP_MULT_ADD
	1 + sizeof(int32) + sizeof(uint64) + sizeof(uint64), // MARSHAL_OP_SIZE_LOOKUP_MULT_SUBTRACT
	1 + sizeof(int32) + sizeof(uint64), // MARSHAL_OP_SIZE_LOOKUP_DIVIDE
	1 + sizeof(int32) + sizeof(uint64) + sizeof(uint64), // MARSHAL_OP_SIZE_LOOKUP_DIVIDE_ADD
	1 + sizeof(int32) + sizeof(uint64) + sizeof(uint64), // MARSHAL_OP_SIZE_LOOKUP_DIVIDE_SUBTRACT
	1 + 1 + sizeof(int32), // MARSHAL_OP_SIZE_WRITE
	1 + 1 + sizeof(int32) + sizeof(uint64), // MARSHAL_OP_SIZE_WRITE_ADD
	1 + 1 + sizeof(int32) + sizeof(uint64), // MARSHAL_OP_SIZE_WRITE_SUBTRACT
	1 + 1 + sizeof(int32) + sizeof(uint64), // MARSHAL_OP_SIZE_WRITE_MULT
	1 + 1 + sizeof(int32) + sizeof(uint64) + sizeof(uint64), // MARSHAL_OP_SIZE_WRITE_MULT_ADD
	1 + 1 + sizeof(int32) + sizeof(uint64) + sizeof(uint64), // MARSHAL_OP_SIZE_WRITE_MULT_SUBTRACT
	1 + 1 + sizeof(int32) + sizeof(uint64), // MARSHAL_OP_SIZE_WRITE_DIVIDE
	1 + 1 + sizeof(int32) + sizeof(uint64) + sizeof(uint64), // MARSHAL_OP_SIZE_WRITE_DIVIDE_ADD
	1 + 1 + sizeof(int32) + sizeof(uint64) + sizeof(uint64), // MARSHAL_OP_SIZE_WRITE_DIVIDE_SUBTRACT
	1, // MARSHAL_OP_CONVERT_NUMBER_MARSHAL_TO_MARSHAL,
	1, // MARSHAL_OP_CONVERT_NUMBER_MEMORY_TO_MARSHAL,
	1, // MARSHAL_OP_CONVERT_NUMBER_MARSHAL_TO_MEMORY,
	1, // MARSHAL_OP_CONVERT_NUMBER_MEMORY_TO_MEMORY,
	1 + 1, // MARSHAL_OP_CONVERT_NUMBER_WITH_PARAM_MARSHAL_TO_MARSHAL,
	1 + 1, // MARSHAL_OP_CONVERT_NUMBER_WITH_PARAM_MEMORY_TO_MARSHAL,
	1 + 1, // MARSHAL_OP_CONVERT_NUMBER_WITH_PARAM_MARSHAL_TO_MEMORY,
	1 + 1, // MARSHAL_OP_CONVERT_NUMBER_WITH_PARAM_MEMORY_TO_MEMORY,
	1 + 1 + sizeof(int64) * 5, // MARSHAL_OP_CONVERT_EXPRESSION_INTEGER_MARSHAL_TO_MARSHAL,
	1 + 1 + sizeof(int64) * 5, // MARSHAL_OP_CONVERT_EXPRESSION_INTEGER_MEMORY_TO_MARSHAL,
	1 + 1 + sizeof(int64) * 5, // MARSHAL_OP_CONVERT_EXPRESSION_INTEGER_MARSHAL_TO_MEMORY,
	1 + 1 + sizeof(int64) * 5, // MARSHAL_OP_CONVERT_EXPRESSION_INTEGER_MEMORY_TO_MEMORY,
	1 + 1 + sizeof(double) + sizeof(double), // MARSHAL_OP_CONVERT_EXPRESSION_DOUBLE_MARSHAL_TO_MARSHAL,
	1 + 1 + sizeof(double) + sizeof(double), // MARSHAL_OP_CONVERT_EXPRESSION_DOUBLE_MEMORY_TO_MARSHAL,
	1 + 1 + sizeof(double) + sizeof(double), // MARSHAL_OP_CONVERT_EXPRESSION_DOUBLE_MARSHAL_TO_MEMORY,
	1 + 1 + sizeof(double) + sizeof(double), // MARSHAL_OP_CONVERT_EXPRESSION_DOUBLE_MEMORY_TO_MEMORY,
	1 + sizeof(uint16), // MARSHAL_OP_CONVERT_TO_TEXT,
	1 + sizeof(uint32), // MARSHAL_OP_CONVERT_STRUCT,
	1 + 1 + sizeof(double) + sizeof(double), // MARSHAL_OP_CONVERT_UNORDERD_ENUM_TO_NUMBER_FROM,
	1 + 1 + sizeof(double) + sizeof(double), // MARSHAL_OP_CONVERT_UNORDERD_ENUM_TO_NUMBER_TO,
	1 + sizeof(double) + sizeof(double), // MARSHAL_OP_CONVERT_NUMBER_TO_SLOT_FROM,
	1 + 1 + sizeof(double) + sizeof(double), // MARSHAL_OP_CONVERT_NUMBER_TO_SLOT_TO,
	1, // MARSHAL_OP_CONVERT_INTEGER_TO_SLOT,
	1 + sizeof(uint16), // MARSHAL_OP_CONVERT_TEXT_TO_SLOT,
	1, // MARSHAL_OP_MEMCPY_NULL_TERMINATED,
	1, // MARSHAL_OP_MEMCPY_1X,
	1, // MARSHAL_OP_MEMCPY_2X,
	1, // MARSHAL_OP_MEMCPY_4X,
	1, // MARSHAL_OP_MEMCPY_8X,
	1, // MARSHAL_OP_MEMCPY_256X
	1 + 1 + sizeof(int32) + sizeof(int64), // MARSHAL_OP_MEMSET
	1 + sizeof(uint32), // MARSHAL_OP_JUMP
	1 + sizeof(size_t) + sizeof(size_t)}; // MARSHAL_OP_DEBUG_OFFSET


boolean mararshal_transform_execute_struct(MarshalHandleHeader *from, MarshalHandleHeader *to, uint8 *memory_from, uint8 *memory_to, uint8 *instructions, uint32 execution_position, uint64 loop, MarshalTransformAllocation **allocation_list, uint *allocation_list_length)
{
//	void (*convert_func)(void* read, void* write, MarshalConvertParam * param);
	MarshalConvertParam param;
	MarshalAllocationID allocation_id;
	MarshalTypeID lookup_type;
	size_t lookup_offset, size = 1, text_size = 0, alloc_size = 1, set_size_to = 1, set_size_from = 1, size_of_from, size_of_to;
	uint8 *read_base, *write_base, *op, *pointer, *read, *write, *read_indirected, *write_indirected, conversion, slot;
	uint32 u32, size_of, fold_count = 0, folds[8] = {1, 1, 1, 1, 1, 1, 1, 1};
	uint16 from_type = 0, to_type = 0, u16;
	uint64 i, j, u64, value;
	int32 i32;
	int64 i64_array[6];
	double value_d, value_d2, d; 

#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
	if(instructions[execution_position] != MARSHAL_OP_START)
		printf("Marshal Error: Start missing from instructions position\n");
#endif
	memcpy(&size_of_from, &instructions[execution_position + 1 + sizeof(uint16) + sizeof(uint16) + sizeof(uint32)], sizeof(size_t));
	memcpy(&size_of_to, &instructions[execution_position + 1 + sizeof(uint16) + sizeof(uint16) + sizeof(uint32) + sizeof(size_t)], sizeof(size_t));
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
	printf("START Sizeof %u -> %u\n", (uint)size_of_from, (uint)size_of_to);
#endif
	execution_position += 1 + sizeof(uint16) + sizeof(uint16) + sizeof(uint32) + sizeof(size_t) + sizeof(size_t);

	for(i = 0; i < loop; i++)
	{
		read_base = &memory_from[i * size_of_from];
		write_base = &memory_to[i * size_of_to];
		read = read_indirected = read_base;
		write = write_indirected = write_base;
		for(op = &instructions[execution_position]; *op != MARSHAL_OP_END;)
		{

			switch(*op++)
			{
				case MARSHAL_OP_START :
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - START\n");
#endif
					op += sizeof(uint16);
					op += sizeof(uint16);
					op += sizeof(uint32);
					op += sizeof(size_t);
					op += sizeof(size_t);
				break;
				case MARSHAL_OP_FROM_OFFSET32 :
					memcpy(&u32, op, sizeof(uint32));
					op += sizeof(uint32);
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - OFFSET_FROM %u (was %u)\n", u32, (uint32)(read - read_base));
#endif
					read_indirected = read = &read_base[u32];
				break;
				case MARSHAL_OP_TO_OFFSET32 :
					memcpy(&u32, op, sizeof(uint32));
					op += sizeof(uint32);
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - OFFSET_TO %u (was %u)\n", u32, (uint)(write - write_base));
#endif
					write_indirected = write = &write_base[u32];
				break;
				case MARSHAL_OP_FROM_INDIRECT_POINTER:
					memcpy(&read_indirected, read, sizeof(void *));
					if(read_indirected == NULL)
						size = alloc_size = 0;
					read += sizeof(void *);
					set_size_from = 0;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - FROM INDIRECT POINTER %p\n", read_indirected);
#endif
				break;
				case MARSHAL_OP_FROM_INDIRECT_MARSHAL_NUMBERS:
					memcpy(&u32, read, sizeof(uint32));
					read_indirected = NULL;
					size = alloc_size = 0;
					if(u32 != MARSHAL_ALLOCATION_NULL &&
						(read_indirected = marshal_allocation_get(from, u32, &set_size_from, &lookup_type, folds, &fold_count)) != NULL)
					{
						if(lookup_type < MARSHAL_TYPE_END_OF_NUMBERS)
							size = alloc_size = set_size_from >> marshal_type_shift[lookup_type];
						else
							read_indirected = NULL;
						from_type = lookup_type;
					}
					read += sizeof(MarshalTypeID);
					set_size_from = 0;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - FROM INDIRECT MARSHAL NUMBERS %p \n", read_indirected);
#endif
				break;
				case MARSHAL_OP_FROM_INDIRECT_MARSHAL_TYPED:
					memcpy(&u16, op, sizeof(uint16));
					op += sizeof(uint16);
					memcpy(&size_of, op, sizeof(uint32));
					op += sizeof(uint32);
					memcpy(&u32, read, sizeof(uint32));
					read_indirected = NULL;
					size = alloc_size = 0;
					if(u32 != MARSHAL_ALLOCATION_NULL && (read_indirected = marshal_allocation_get(from, u32, &set_size_from, &lookup_type, folds, &fold_count)) != NULL)
					{
						if((MarshalTypeID)u16 == lookup_type)
							size = alloc_size = set_size_from / size_of;
						else
							read_indirected = NULL;
					}
					read += sizeof(MarshalTypeID);
					set_size_from = 0;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - FROM INDIRECT MARSHAL TYPED %p\n", read_indirected);
#endif
				break;
				case MARSHAL_OP_ALLOCATE_MEMORY : 
					memcpy(&u32, op, sizeof(uint32));
					op += sizeof(uint32);
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - ALLOCATE_MEMORY (sizeof %u)\n", u32);
#endif
					if(read_indirected)
					{
						write_indirected = malloc(alloc_size * u32);
						if(write_indirected == NULL)
							return FALSE;
						memcpy(write, &write_indirected, sizeof(void *));
					}
					set_size_to = 0;
					write += sizeof(void *);
				break;
				case MARSHAL_OP_ALLOCATE_MEMORY_DEFER:
					memcpy(&u32, op, sizeof(uint32));
					op += sizeof(uint32);
					from_type |= u32 & 0xFFFF;
					to_type |= (u32 >> 16) & 0xFFFF;
					memcpy(&size_of, op, sizeof(uint32));
					op += sizeof(uint32);
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - ALLOCATE_MEMORY_DEFER (sizeof %u)\n", size_of);
#endif
					if(read_indirected)
					{
						if(!marshal_transform_allocate_defer(NULL, read_indirected, allocation_id, &write_indirected, &allocation_id, 0, u32, alloc_size, size_of, allocation_list, allocation_list_length))
						{
							memcpy(write, &write_indirected, sizeof(void *));
							write_indirected = NULL;
						}else
							memcpy(write, &write_indirected, sizeof(void *));
						if(write_indirected == NULL)
							return FALSE;
					}else
					{
						write_indirected = NULL;
						memcpy(write, &write_indirected, sizeof(void *));
					}
					write += sizeof(void *);
				break;
				case MARSHAL_OP_ALLOCATE_MEMORY_STRUCT_DEFER:
					memcpy(&u32, op, sizeof(uint32));
					op += sizeof(uint32);
					memcpy(&size_of, op, sizeof(uint32));
					op += sizeof(uint32);
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - ALLOCATE_MEMORY_STRUCT_DEFER (sizeof %u)\n", size_of);
#endif
					if(read_indirected)
					{
						marshal_transform_allocate_defer(NULL, read_indirected, allocation_id, &write_indirected, &allocation_id, 0, u32, alloc_size, size_of, allocation_list, allocation_list_length);
						if(write_indirected == NULL)
							return FALSE;
						memcpy(write, &write_indirected, sizeof(void *));
					}else
					{
						write_indirected = NULL;
						memcpy(write, &write_indirected, sizeof(void *));
					}

					write += sizeof(void *);
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_ALLOCATE_MARSHAL:
					memcpy(&u32, op, sizeof(uint32));
					op += sizeof(uint32);
					from_type |= u32 & 0xFFFF;
					to_type |= (u32 >> 16) & 0xFFFF;
					memcpy(&size_of, op, sizeof(uint32));
					op += sizeof(uint32);
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - ALLOCATE_MARSHA (sizeof %u)\n", size_of);
#endif
					if(read_indirected)
					{
						write_indirected = marshal_allocation_allocate_raw(to, size_of * alloc_size, to_type, &allocation_id, NULL, 0);
						if(write_indirected == NULL)
							return FALSE;
						memcpy(write, &allocation_id, sizeof(MarshalAllocationID));
					}
					write += sizeof(MarshalAllocationID);
				break;
				case MARSHAL_OP_ALLOCATE_MARSHAL_DEFER:
					memcpy(&u32, op, sizeof(uint32));
					op += sizeof(uint32);
					from_type |= u32 & 0xFFFF;
					to_type |= (u32 >> 16) & 0xFFFF;
					memcpy(&size_of, op, sizeof(uint32));
					op += sizeof(uint32);
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - ALLOCATE_MARSHAL_DEFER (sizeof %u)\n", size_of);
#endif
					if(read_indirected)
					{
						if(!marshal_transform_allocate_defer(to, read_indirected, allocation_id, &write_indirected, &allocation_id, to_type, u32, alloc_size, size_of, allocation_list, allocation_list_length))
							write_indirected = NULL;
						memcpy(write, &allocation_id, sizeof(MarshalAllocationID));
						if(write_indirected == NULL)
							return FALSE;
					}else
					{
						write_indirected = NULL;
						memcpy(write, &write_indirected, sizeof(void *));
					}
					write += sizeof(MarshalAllocationID);
				break;
				case MARSHAL_OP_ALLOCATE_MARSHAL_STRUCT_DEFER :
					memcpy(&u32, &op[sizeof(uint32)], sizeof(uint32));
					to_type = (u32 >> 16) & 0xFFFF;
					memcpy(&u32, op, sizeof(uint32));
					op += sizeof(uint32) * 2;
					memcpy(&size_of, op, sizeof(uint32));
					op += sizeof(uint32);
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - ALLOCATE_MARSHAL_STRUCT_DEFER (sizeof %u)\n", size_of);
#endif
					if(read_indirected)
					{
						marshal_transform_allocate_defer(to, read_indirected, allocation_id, &write_indirected, &allocation_id, to_type, u32, alloc_size, size_of, allocation_list, allocation_list_length);
						if(write_indirected == NULL)
							return FALSE;
						memcpy(write, &allocation_id, sizeof(MarshalAllocationID));
					}else
					{
						write_indirected = NULL;
						memcpy(write, &write_indirected, sizeof(void *));
					}
					write += sizeof(MarshalAllocationID);
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_SIZE_SET :
					memcpy(&u32, op, sizeof(uint32));
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - SET SIZE %u\n", u32);
#endif
					alloc_size = size = set_size_from = set_size_to = folds[0] = u32;
					op += sizeof(uint32);
				break;
				case MARSHAL_OP_SIZE_CLAMP:
					memcpy(&u32, op, sizeof(uint32));
					set_size_to = u32;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - CLAMP SIZE %u\n", u32);
#endif
					if(set_size_to < size)
						alloc_size = size = set_size_to;
					op += sizeof(uint32);
				break;
				case MARSHAL_OP_SIZE_STRING :
					if(read_indirected != NULL)
					{
						for(alloc_size = 0; read_indirected[alloc_size] != '\0'; alloc_size++);
						alloc_size++;
					}
				break;
				case MARSHAL_OP_SIZE_STRING_CONVERT :
					memcpy(&u16, op, sizeof(uint16));
					op += sizeof(uint16);					
					to_type |= u16;
					if(read_indirected)
						alloc_size = marshal_convert_text_length(from, read_indirected, size, to_type);
				break;
				case MARSHAL_OP_ALLOC_SET:
					memcpy(&u32, op, sizeof(uint32));
					set_size_to = u32;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - CLAMP ALLOC %u\n", u32);
#endif
					alloc_size = set_size_to = u32;
					op += sizeof(uint32);
				break;
				case MARSHAL_OP_DIMENSION_SET :
					conversion = *op++;
					memcpy(&u32, op, sizeof(uint32));
					op += sizeof(uint32);
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - SET DIMENSION[%u] %u\n", (uint)conversion, u32);
#endif
					folds[conversion] = u32;
					fold_count = conversion;
					alloc_size *= u32;
					size *= u32;
				break;
				case MARSHAL_OP_SIZE_LOOKUP :
					conversion = *op++;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - LOOKUP (type %u dimention %u)\n", (uint32)(conversion & 0xF), (uint32)(conversion >> 4));
#endif
					memcpy(&i32, op, sizeof(int32));
					op += sizeof(int32);
					marshal_generated_conversion(&read[i32], (uint8 *)&u64, (uint8)(((MARSHAL_TYPE_UINT64 & 0xF) << 4) | conversion), 1);
					fold_count = (conversion >> 4);
					folds[fold_count] = u64;
					alloc_size *= u64;
					size *= u64;
				break;
				case MARSHAL_OP_SIZE_LOOKUP_ADD :
					conversion = *op++;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - LOOKUP_ADD (type %u dimention %u)\n", (uint32)(conversion & 0xF), (uint32)(conversion >> 4));
#endif
					memcpy(&i32, op, sizeof(int32));
					op += sizeof(int32);
					marshal_generated_conversion(&read[i32], (uint8*)&u64, (uint8)(((MARSHAL_TYPE_UINT64 & 0xF) << 4) | conversion), 1);
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 += value;
					fold_count = (conversion >> 4);
					folds[fold_count] = u64;
					alloc_size *= u64;
					size *= u64;
				break;
				case MARSHAL_OP_SIZE_LOOKUP_SUBTRACT :
					conversion = *op++;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - LOOKUP_SUBTRACT (type %u dimention %u)\n", (uint32)(conversion & 0xF), (uint32)(conversion >> 4));
#endif
					memcpy(&i32, op, sizeof(int32));
					op += sizeof(int32);
					marshal_generated_conversion(&read[i32], (uint8*)&u64, (uint8)(((MARSHAL_TYPE_UINT64 & 0xF) << 4) | conversion), 1);
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 -= value;
					fold_count = (conversion >> 4);
					folds[fold_count] = u64;
					alloc_size *= u64;
					size *= u64;
				break;
				case MARSHAL_OP_SIZE_LOOKUP_MULT :
					conversion = *op++;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - LOOKUP_MULT (type %u dimention %u)\n", (uint32)(conversion & 0xF), (uint32)(conversion >> 4));
#endif
					memcpy(&i32, op, sizeof(int32));
					op += sizeof(int32);
					marshal_generated_conversion(&read[i32], (uint8*)&u64, (uint8)(((MARSHAL_TYPE_UINT64 & 0xF) << 4) | conversion), 1);
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 *= value;
					fold_count = (conversion >> 4);
					folds[fold_count] = u64;
					alloc_size *= u64;
					size *= u64;
				break;
				case MARSHAL_OP_SIZE_LOOKUP_MULT_ADD :
					conversion = *op++;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - LOOKUP_MULT_ADD (type %u dimention %u)\n", (uint32)(conversion & 0xF), (uint32)(conversion >> 4));
#endif
					memcpy(&i32, op, sizeof(int32));
					op += sizeof(int32);
					marshal_generated_conversion(&read[i32], (uint8*)&u64, (uint8)(((MARSHAL_TYPE_UINT64 & 0xF) << 4) | conversion), 1);
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 *= value;
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 += value;
					fold_count = (conversion >> 4);
					folds[fold_count] = u64;
					alloc_size *= u64;
					size *= u64;
				break;
				case MARSHAL_OP_SIZE_LOOKUP_MULT_SUBTRACT:
					conversion = *op++;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - LOOKUP_MULT_SUBTRACT (type %u dimention %u)\n", (uint32)(conversion & 0xF), (uint32)(conversion >> 4));
#endif
					memcpy(&i32, op, sizeof(int32));
					op += sizeof(int32);
					marshal_generated_conversion(&read[i32], (uint8*)&u64, (uint8)(((MARSHAL_TYPE_UINT64 & 0xF) << 4) | conversion), 1);
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 *= value;
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 -= value;
					fold_count = (conversion >> 4);
					folds[fold_count] = u64;
					alloc_size *= u64;
					size *= u64;
				break;
				case MARSHAL_OP_SIZE_LOOKUP_DIVIDE:
					conversion = *op++;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - LOOKUP_DIVIDE (type %u dimention %u)\n", (uint32)(conversion & 0xF), (uint32)(conversion >> 4));
#endif
					memcpy(&i32, op, sizeof(int32));
					op += sizeof(int32);
					marshal_generated_conversion((uint8*)&read[i32], (uint8*)&u64, (uint8)(((MARSHAL_TYPE_UINT64 & 0xF) << 4) | conversion), 1);
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 /= value;
					fold_count = (conversion >> 4);
					folds[fold_count] = u64;
					alloc_size *= u64;
					size *= u64;
				break;
				case MARSHAL_OP_SIZE_LOOKUP_DIVIDE_ADD:
					conversion = *op++;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - LOOKUP_DIVIDE_ADD (type %u dimention %u)\n", (uint32)(conversion & 0xF), (uint32)(conversion >> 4));
#endif
					memcpy(&i32, op, sizeof(int32));
					op += sizeof(int32);
					marshal_generated_conversion((uint8*)&read[i32], (uint8*)&u64, (uint8)(((MARSHAL_TYPE_UINT64 & 0xF) << 4) | conversion), 1);
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 /= value;
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 += value;
					fold_count = (conversion >> 4);
					folds[fold_count] = u64;
					alloc_size *= u64;
					size *= u64;
				break;
				case MARSHAL_OP_SIZE_LOOKUP_DIVIDE_SUBTRACT:
					conversion = *op++;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - LOOKUP_DIVIDE_SUBTRACT (type %u dimention %u)\n", (uint32)(conversion & 0xF), (uint32)(conversion >> 4));
#endif
					memcpy(&i32, op, sizeof(int32));
					op += sizeof(int32);
					marshal_generated_conversion((uint8*)&read[i32], (uint8*)&u64, (uint8)(((MARSHAL_TYPE_UINT64 & 0xF) << 4) | conversion), 1);
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 /= value;
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 -= value;
					fold_count = (conversion >> 4);
					folds[fold_count] = u64;
					alloc_size *= u64;
					size *= u64;
				break;
				case MARSHAL_OP_SIZE_WRITE :
					conversion = *op++;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - WRITE (type %u dimention %u)\n", (uint32)(conversion & 0xF), (uint32)(conversion >> 4));
#endif
					memcpy(&i32, op, sizeof(int32));
					op += sizeof(int32);
					u64 = alloc_size;
					for(j = 0; j < fold_count && j < (conversion >> 4); j++)
						u64 /= folds[j];
					if(u64 > folds[j] && (conversion >> 4) < fold_count)
						u64 = folds[j];
					marshal_generated_conversion((uint8*)&u64, &write[i32], (uint8)((conversion << 4) | (MARSHAL_TYPE_UINT64 & 0xF)), 1);
				break;
				case MARSHAL_OP_SIZE_WRITE_ADD:
					conversion = *op++;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - WRITE_ADD (type %u dimention %u)\n", (uint32)(conversion & 0xF), (uint32)(conversion >> 4));
#endif
					memcpy(&i32, op, sizeof(int32));
					op += sizeof(int32);
					u64 = alloc_size;
					for(j = 0; j < fold_count && (conversion >> 4); j++)
						u64 /= folds[j];
					if(u64 > folds[j] && (conversion >> 4) < fold_count)
						u64 = folds[j];
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 -= value;
					marshal_generated_conversion((uint8*)&u64, &write[i32], (uint8)((MARSHAL_TYPE_UINT64 << 4) | (conversion & 0xF)), 1);
				break;
				case MARSHAL_OP_SIZE_WRITE_SUBTRACT:
					conversion = *op++;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - WRITE_SUBTRACT (type %u dimention %u)\n", (uint32)(conversion & 0xF), (uint32)(conversion >> 4));
#endif
					memcpy(&i32, op, sizeof(int32));
					op += sizeof(int32);
					u64 = alloc_size;
					for(j = 0; j < fold_count && (conversion >> 4); j++)
						u64 /= folds[j];
					if(u64 > folds[j] && (conversion >> 4) < fold_count)
						u64 = folds[j];
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 += value;
					marshal_generated_conversion((uint8*)&u64, &write[i32], (uint8)((conversion << 4) | (MARSHAL_TYPE_UINT64 & 0xF)), 1);
				break;
				case MARSHAL_OP_SIZE_WRITE_MULT:
					conversion = *op++;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - WRITE_MULT (type %u dimention %u)\n", (uint32)(conversion & 0xF), (uint32)(conversion >> 4));
#endif
					memcpy(&i32, op, sizeof(int32));
					op += sizeof(int32);
					u64 = alloc_size;
					for(j = 0; j < fold_count && (conversion >> 4); j++)
						u64 /= folds[j];
					if(u64 > folds[j] && (conversion >> 4) < fold_count)
						u64 = folds[j];
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 /= value;
					marshal_generated_conversion((uint8*)&u64, &write[i32], (uint8)((MARSHAL_TYPE_UINT64 << 4) | (conversion & 0xF)), 1);
				break;
				case MARSHAL_OP_SIZE_WRITE_MULT_ADD:
					conversion = *op++;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - WRITE_MULT_ADD (type %u dimention %u)\n", (uint32)(conversion & 0xF), (uint32)(conversion >> 4));
#endif
					memcpy(&i32, op, sizeof(int32));
					op += sizeof(int32);
					u64 = alloc_size;
					for(j = 0; j < fold_count && (conversion >> 4); j++)
						u64 /= folds[j];
					if(u64 > folds[j] && (conversion >> 4) < fold_count)
						u64 = folds[j];
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 -= value;
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 /= value;
					marshal_generated_conversion((uint8*)&u64, &write[i32], (uint8)((conversion << 4) | (MARSHAL_TYPE_UINT64 & 0xF)), 1);
				break;
				case MARSHAL_OP_SIZE_WRITE_MULT_SUBTRACT:
					conversion = *op++;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - WRITE_MULT_SUBTRACT (type %u dimention %u)\n", (uint32)(conversion & 0xF), (uint32)(conversion >> 4));
#endif
					memcpy(&i32, op, sizeof(int32));
					op += sizeof(int32);
					u64 = alloc_size;
					for(j = 0; j < fold_count && (conversion >> 4); j++)
						u64 /= folds[j];
					if(u64 > folds[j] && (conversion >> 4) < fold_count)
						u64 = folds[j];
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 += value;
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 /= value;
					marshal_generated_conversion((uint8*)&u64, &write[i32], (uint8)((MARSHAL_TYPE_UINT64 << 4) | (conversion & 0xF)), 1);
				break;
				case MARSHAL_OP_SIZE_WRITE_DIVIDE:
					conversion = *op++;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - WRITE_DIVID (type %u dimention %u)\n", (uint32)(conversion & 0xF), (uint32)(conversion >> 4));
#endif
					memcpy(&i32, op, sizeof(int32));
					op += sizeof(int32);
					u64 = alloc_size;
					for(j = 0; j < fold_count && (conversion >> 4); j++)
						u64 /= folds[j];
					if(u64 > folds[j] && (conversion >> 4) < fold_count)
						u64 = folds[j];
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 *= value;
					marshal_generated_conversion((uint8*)&u64, &write[i32], (uint8)((conversion << 4) | (MARSHAL_TYPE_UINT64 & 0xF)), 1);
				break;
				case MARSHAL_OP_SIZE_WRITE_DIVIDE_ADD:
					conversion = *op++;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - WRITE_DIVIDE_ADD (type %u dimention %u)\n", (uint32)(conversion & 0xF), (uint32)(conversion >> 4));
#endif
					memcpy(&i32, op, sizeof(int32));
					op += sizeof(int32);
					u64 = alloc_size;
					for(j = 0; j < fold_count && (conversion >> 4); j++)
						u64 /= folds[j];
					if(u64 > folds[j] && (conversion >> 4) < fold_count)
						u64 = folds[j];
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 -= value;
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 /= value;
					marshal_generated_conversion((uint8*)&u64, &write[i32], (uint8)((conversion << 4) | (MARSHAL_TYPE_UINT64 & 0xF)), 1);
				break;
				case MARSHAL_OP_SIZE_WRITE_DIVIDE_SUBTRACT:
					conversion = *op++;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - WRITE_DIVIDE_SUBTRACT (type %u dimention %u)\n", (uint32)(conversion & 0xF), (uint32)(conversion >> 4));
#endif
					memcpy(&i32, op, sizeof(int32));
					op += sizeof(int32);
					u64 = alloc_size;
					for(j = 0; j < fold_count && (conversion >> 4); j++)
						u64 /= folds[j];
					if(u64 > folds[j] && (conversion >> 4) < fold_count)
						u64 = folds[j];
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 += value;
					memcpy(&value, op, sizeof(uint64));
					op += sizeof(uint64);
					u64 *= value;
					marshal_generated_conversion((uint8*)&u64, &write[i32], (uint8)((conversion << 4) | (MARSHAL_TYPE_UINT64 & 0xF)), 1);
				break;
				case MARSHAL_OP_CONVERT_NUMBER_MARSHAL_TO_MARSHAL:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - CONVERT %u\n", from_type, to_type);
#endif
					if(read_indirected != NULL)
					{
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
						if(read_indirected == read)
							printf("   - read offset %u\n", read - read_base);
						if(write_indirected == write)
							printf("   - write offset %u\n", write - write_base);
#endif
						marshal_generated_conversion_read_write(read_indirected, write_indirected, (uint8)(from_type | (to_type << 4)), size);
					}
					if(write_indirected == write)
						write += set_size_to << marshal_type_shift[to_type];
					if(read_indirected == read)
						read += set_size_from << marshal_type_shift[from_type];
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_CONVERT_NUMBER_MARSHAL_TO_MEMORY:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - CONVERT %u\n", from_type, to_type);
#endif
					if(read_indirected != NULL)
					{
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
						if(read_indirected == read)
							printf("   - read offset %u\n", read - read_base);
						if(write_indirected == write)
							printf("   - write offset %u\n", write - write_base);
#endif
						marshal_generated_conversion_read(read_indirected, write_indirected, (uint8)(from_type | (to_type << 4)), size);
					}
					if(write_indirected == write)
						write += set_size_to << marshal_type_shift[to_type];
					if(read_indirected == read)
						read += set_size_from << marshal_type_shift[from_type];
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_CONVERT_NUMBER_MEMORY_TO_MARSHAL:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - CONVERT %u\n", from_type, to_type);
#endif
					if(read_indirected != NULL)
					{
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
						if(read_indirected == read)
							printf("   - read offset %u\n", read - read_base);
						if(write_indirected == write)
							printf("   - write offset %u\n", write - write_base);
#endif
						marshal_generated_conversion_write(read_indirected, write_indirected, (uint8)(from_type | (to_type << 4)), size);
					}
					if(write_indirected == write)
						write += set_size_to << marshal_type_shift[to_type];
					if(read_indirected == read)
						read += set_size_from << marshal_type_shift[from_type];
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_CONVERT_NUMBER_MEMORY_TO_MEMORY:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - CONVERT %u\n", from_type, to_type);
#endif
					if(read_indirected != NULL)
					{
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
						if(read_indirected == read)
							printf("   - read offset %u\n", read - read_base);
						if(write_indirected == write)
							printf("   - write offset %u\n", write - write_base);
#endif
						marshal_generated_conversion(read_indirected, write_indirected, (uint8)(from_type | (to_type << 4)), size);
					}
					if(write_indirected == write)
						write += set_size_to << marshal_type_shift[to_type];
					if(read_indirected == read)
						read += set_size_from << marshal_type_shift[from_type];
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_CONVERT_NUMBER_WITH_PARAM_MARSHAL_TO_MARSHAL:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - CONVERT %u With Param (type was %u %u op %u %u)\n", (uint32)(from_type | ((uint16)*op & 0x0F)), (uint32)from_type, (uint32)to_type, (uint32)*op & 0x0F, ((uint32)*op >> 4) & 0x0F);
#endif
					conversion = from_type | (to_type << 4) | *op;
					if(read_indirected != NULL)
					{
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
						if(read_indirected == read)
							printf("   - read offset %u\n", read - read_base);
						if(write_indirected == write)
							printf("   - write offset %u\n", write - write_base);
#endif
						marshal_generated_conversion_read_write(read_indirected, write_indirected, conversion, size);
					}
					if(write_indirected == write)
						write += set_size_to << marshal_type_shift[*op >> 4];
					if(read_indirected == read)
						read += set_size_from << marshal_type_shift[*op & 0x0F];
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
					op++;
					break;

				case MARSHAL_OP_CONVERT_NUMBER_WITH_PARAM_MARSHAL_TO_MEMORY:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - CONVERT %u With Param (type was %u %u op %u %u)\n", (uint32)(from_type | ((uint16)*op & 0x0F)), (uint32)from_type, (uint32)to_type, (uint32)*op & 0x0F, ((uint32)*op >> 4) & 0x0F);
#endif
					conversion = from_type | (to_type << 4) | *op;
					if(read_indirected != NULL)
					{
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
						if(read_indirected == read)
							printf("   - read offset %u\n", read - read_base);
						if(write_indirected == write)
							printf("   - write offset %u\n", write - write_base);
#endif
						marshal_generated_conversion_read(read_indirected, write_indirected, conversion, size);
					}
					if(write_indirected == write)
						write += set_size_to << marshal_type_shift[*op >> 4];
					if(read_indirected == read)
						read += set_size_from << marshal_type_shift[*op & 0x0F];
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
					op++;
					break;

				case MARSHAL_OP_CONVERT_NUMBER_WITH_PARAM_MEMORY_TO_MARSHAL:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - CONVERT %u With Param (type was %u %u op %u %u)\n", (uint32)(from_type | ((uint16)*op & 0x0F)), (uint32)from_type, (uint32)to_type, (uint32)*op & 0x0F, ((uint32)*op >> 4) & 0x0F);
#endif
					conversion = from_type | (to_type << 4) | *op;
					if(read_indirected != NULL)
					{
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
						if(read_indirected == read)
							printf("   - read offset %u\n", read - read_base);
						if(write_indirected == write)
							printf("   - write offset %u\n", write - write_base);
#endif
						marshal_generated_conversion_write(read_indirected, write_indirected, conversion, size);
					}
					if(write_indirected == write)
						write += set_size_to << marshal_type_shift[*op >> 4];
					if(read_indirected == read)
						read += set_size_from << marshal_type_shift[*op & 0x0F];
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
					op++;
					break;

				case MARSHAL_OP_CONVERT_NUMBER_WITH_PARAM_MEMORY_TO_MEMORY:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - CONVERT %u With Param (type was %u %u op %u %u)\n", (uint32)(from_type | ((uint16)*op & 0x0F)), (uint32)from_type, (uint32)to_type, (uint32)*op & 0x0F, ((uint32)*op >> 4) & 0x0F);
#endif
					conversion = from_type | (to_type << 4) | *op;
					if(read_indirected != NULL)
					{
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
						if(read_indirected == read)
							printf("   - read offset %u\n", read - read_base);
						if(write_indirected == write)
							printf("   - write offset %u\n", write - write_base);
#endif
						marshal_generated_conversion_read_write(read_indirected, write_indirected, conversion, size);
					}
					if(write_indirected == write)
						write += set_size_to << marshal_type_shift[*op >> 4];
					if(read_indirected == read)
						read += set_size_from << marshal_type_shift[*op & 0x0F];
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
					op++;
				break;
				case MARSHAL_OP_CONVERT_EXPRESSION_INTEGER_MARSHAL_TO_MARSHAL :
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - CONVERT EXPRESSION INTEGER MARSHAL_TO_MARSHAL  %u With Param (type was %u %u op %u %u)\n", (uint32)(from_type | ((uint16)*op & 0x0F)), (uint32)from_type, (uint32)to_type, (uint32)*op & 0x0F, ((uint32)*op >> 4) & 0x0F);
#endif
					conversion = from_type | (to_type << 4) | *op;
					if(write_indirected == write)
						write += set_size_to << marshal_type_shift[*op >> 4];
					if(read_indirected == read)
						read += set_size_from << marshal_type_shift[*op & 0x0F];
					op++;
					if(read_indirected != NULL)
					{
						memcpy(i64_array, op, sizeof(int64) * MARSHAL_TIEP_COUNT);
						marshal_generated_conversion_integer(read_indirected, write_indirected, conversion, size, i64_array[MARSHAL_TIEP_FIRST_MULT],
							i64_array[MARSHAL_TIEP_FIRST_DIV],
							i64_array[MARSHAL_TIEP_ADD],
							i64_array[MARSHAL_TIEP_SUBTRACT],
							i64_array[MARSHAL_TIEP_SECOND_MULT],
							i64_array[MARSHAL_TIEP_SECOND_DIV]);
					}
					op += sizeof(int64) * MARSHAL_TIEP_COUNT;
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_CONVERT_EXPRESSION_INTEGER_MEMORY_TO_MARSHAL :
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - CONVERT EXPRESSION INTEGER MEMORY_TO_MARSHAL  %u With Param (type was %u %u op %u %u)\n", (uint32)(from_type | ((uint16)*op & 0x0F)), (uint32)from_type, (uint32)to_type, (uint32)*op & 0x0F, ((uint32)*op >> 4) & 0x0F);
#endif
					conversion = from_type | (to_type << 4) | *op;
					if(write_indirected == write)
						write += set_size_to << marshal_type_shift[*op >> 4];
					if(read_indirected == read)
						read += set_size_from << marshal_type_shift[*op & 0x0F];
					op++;
					if(read_indirected != NULL)
					{
						memcpy(i64_array, op, sizeof(int64) * MARSHAL_TIEP_COUNT);
						marshal_generated_conversion_write_integer(read_indirected, write_indirected, conversion, size, i64_array[MARSHAL_TIEP_FIRST_MULT],
							i64_array[MARSHAL_TIEP_FIRST_DIV],
							i64_array[MARSHAL_TIEP_ADD],
							i64_array[MARSHAL_TIEP_SUBTRACT],
							i64_array[MARSHAL_TIEP_SECOND_MULT],
							i64_array[MARSHAL_TIEP_SECOND_DIV]);
					}
					op += sizeof(int64) * MARSHAL_TIEP_COUNT;
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_CONVERT_EXPRESSION_INTEGER_MARSHAL_TO_MEMORY :
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - CONVERT EXPRESSION INTEGER MARSHAL_TO_MEMORY  %u With Param (type was %u %u op %u %u)\n", (uint32)(from_type | ((uint16)*op & 0x0F)), (uint32)from_type, (uint32)to_type, (uint32)*op & 0x0F, ((uint32)*op >> 4) & 0x0F);
#endif
					conversion = from_type | (to_type << 4) | *op;
					if(write_indirected == write)
						write += set_size_to << marshal_type_shift[*op >> 4];
					if(read_indirected == read)
						read += set_size_from << marshal_type_shift[*op & 0x0F];
					op++;
					if(read_indirected != NULL)
					{
						memcpy(i64_array, op, sizeof(int64) * MARSHAL_TIEP_COUNT);
						marshal_generated_conversion_read_integer(read_indirected, write_indirected, conversion, size, i64_array[MARSHAL_TIEP_FIRST_MULT],
							i64_array[MARSHAL_TIEP_FIRST_DIV],
							i64_array[MARSHAL_TIEP_ADD],
							i64_array[MARSHAL_TIEP_SUBTRACT],
							i64_array[MARSHAL_TIEP_SECOND_MULT],
							i64_array[MARSHAL_TIEP_SECOND_DIV]);
					}
					op += sizeof(int64) * MARSHAL_TIEP_COUNT;
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_CONVERT_EXPRESSION_INTEGER_MEMORY_TO_MEMORY :
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - CONVERT EXPRESSION INTEGER MEMORY_TO_MEMORY  %u With Param (type was %u %u op %u %u)\n", (uint32)(from_type | ((uint16)*op & 0x0F)), (uint32)from_type, (uint32)to_type, (uint32)*op & 0x0F, ((uint32)*op >> 4) & 0x0F);
#endif
					conversion = from_type | (to_type << 4) | *op;
					if(write_indirected == write)
						write += set_size_to << marshal_type_shift[*op >> 4];
					if(read_indirected == read)
						read += set_size_from << marshal_type_shift[*op & 0x0F];
					op++;
					if(read_indirected != NULL)
					{
						memcpy(i64_array, op, sizeof(int64) * MARSHAL_TIEP_COUNT);
						marshal_generated_conversion_read_write_integer(read_indirected, write_indirected, conversion, size, i64_array[MARSHAL_TIEP_FIRST_MULT],
																															i64_array[MARSHAL_TIEP_FIRST_DIV],
																															i64_array[MARSHAL_TIEP_ADD],
																															i64_array[MARSHAL_TIEP_SUBTRACT],
																															i64_array[MARSHAL_TIEP_SECOND_MULT],
																															i64_array[MARSHAL_TIEP_SECOND_DIV]);
					}
					op += sizeof(int64) * MARSHAL_TIEP_COUNT;
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_CONVERT_EXPRESSION_DOUBLE_MARSHAL_TO_MARSHAL:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - CONVERT EXPRESSION DOUBLE MARSHAL_TO_MARSHAL %u With Param (type was %u %u op %u %u)\n", (uint32)(from_type | ((uint16)*op & 0x0F)), (uint32)from_type, (uint32)to_type, (uint32)*op & 0x0F, ((uint32)*op >> 4) & 0x0F);
#endif
					conversion = from_type | (to_type << 4) | *op;
					if(write_indirected == write)
						write += set_size_to << marshal_type_shift[*op >> 4];
					if(read_indirected == read)
						read += set_size_from << marshal_type_shift[*op & 0x0F];
					op++;
					if(read_indirected != NULL)
					{
						memcpy(&value_d, op, sizeof(double));
						memcpy(&value_d2, &op[sizeof(double)], sizeof(double));
						marshal_generated_conversion_read_write_real(read_indirected, write_indirected, conversion, size, value_d, value_d2);
					}
					op += sizeof(double) * 2;
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_CONVERT_EXPRESSION_DOUBLE_MARSHAL_TO_MEMORY:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - CONVERT EXPRESSION DOUBLE MARSHAL_TO_MEMORY %u With Param (type was %u %u op %u %u)\n", (uint32)(from_type | ((uint16)*op & 0x0F)), (uint32)from_type, (uint32)to_type, (uint32)*op & 0x0F, ((uint32)*op >> 4) & 0x0F);
#endif
					conversion = from_type | (to_type << 4) | *op;
					if(write_indirected == write)
						write += set_size_to << marshal_type_shift[*op >> 4];
					if(read_indirected == read)
						read += set_size_from << marshal_type_shift[*op & 0x0F];
					op++;
					if(read_indirected != NULL)
					{
						memcpy(&value_d, op, sizeof(double));
						memcpy(&value_d2, &op[sizeof(double)], sizeof(double));
						marshal_generated_conversion_read_real(read_indirected, write_indirected, conversion, size, value_d, value_d2);
					}
					op += sizeof(double) * 2;
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_CONVERT_EXPRESSION_DOUBLE_MEMORY_TO_MARSHAL:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - CONVERT EXPRESSION DOUBLE MEMORY_TO_MARSHAL %u With Param (type was %u %u op %u %u)\n", (uint32)(from_type | ((uint16)*op & 0x0F)), (uint32)from_type, (uint32)to_type, (uint32)*op & 0x0F, ((uint32)*op >> 4) & 0x0F);
#endif
					conversion = from_type | (to_type << 4) | *op;
					if(write_indirected == write)
						write += set_size_to << marshal_type_shift[*op >> 4];
					if(read_indirected == read)
						read += set_size_from << marshal_type_shift[*op & 0x0F];
					op++;
					if(read_indirected != NULL)
					{
						memcpy(&value_d, op, sizeof(double));
						memcpy(&value_d2, &op[sizeof(double)], sizeof(double));
						marshal_generated_conversion_write_real(read_indirected, write_indirected, conversion, size, value_d, value_d2);
					}
					op += sizeof(double) * 2;
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_CONVERT_EXPRESSION_DOUBLE_MEMORY_TO_MEMORY:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - CONVERT EXPRESSION DOUBLE MEMORY_TO_MEMORY %u With Param (type was %u %u op %u %u)\n", (uint32)(from_type | ((uint16)*op & 0x0F)), (uint32)from_type, (uint32)to_type, (uint32)*op & 0x0F, ((uint32)*op >> 4) & 0x0F);
#endif
					conversion = from_type | (to_type << 4) | *op;
					if(write_indirected == write)
						write += set_size_to << marshal_type_shift[*op >> 4];
					if(read_indirected == read)
						read += set_size_from << marshal_type_shift[*op & 0x0F];
					op++;
					if(read_indirected != NULL)
					{
						memcpy(&value_d, op, sizeof(double));
						memcpy(&value_d2, &op[sizeof(double)], sizeof(double));
						marshal_generated_conversion_real(read_indirected, write_indirected, conversion, size, value_d, value_d2);
					}
					op += sizeof(double) * 2;
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_CONVERT_TO_TEXT:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - MARSHAL_OP_CONVERT_TO_TEXT\n");
#endif
					memcpy(&u16, op, sizeof(uint16));
					op += sizeof(uint16);
					from_type |= u16;
					if(read_indirected == NULL)
					{
						if(write_indirected != NULL)
							write_indirected[0] = '\0';
					}else
						marshal_convert_text((char *)write_indirected, alloc_size, from, read_indirected, size, from_type);
					if(write_indirected == write)
						write += alloc_size;
					if(read_indirected == read)
					{
						if(u16 < 64)
							read += set_size_from << marshal_type_shift[u16];
						else
							read++; 
					}
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_CONVERT_STRUCT :
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - CONVERT_STRUCT\n");
#endif
					memcpy(&u32, op, sizeof(uint32));
					op += sizeof(uint32);
					if(read_indirected != NULL)
					{
						mararshal_transform_execute_struct(from, to, read_indirected, write_indirected, instructions, u32, size, allocation_list, allocation_list_length);
					}
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_CONVERT_UNORDERD_ENUM_TO_NUMBER_FROM:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - MARSHAL_OP_CONVERT_UNORDERD_ENUM_TO_NUMBER_FROM\n");
#endif
					if(read_indirected != NULL && 
						(pointer = marshal_handle_parse_enum_find(from, (((MarshalTypeID)*op) << 2) + MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD)) != NULL)
					{
						MarshalTypeID enum_value_type;
						size_t shift, enum_count;
						enum_value_type = MARSHAL_PACK_ENUM_UNORDERD_VALUE_TYPE_GET(pointer);
						enum_count = MARSHAL_PACK_ENUM_COUNT_GET(pointer);
						shift = marshal_type_shift[enum_value_type];
						pointer = MARSHAL_PACK_ENUM_UNORDERD_NAME_VALUE_ARRAY(pointer);
						conversion = (to_type << 4) | enum_value_type | op[1];
						memcpy(&value_d, &op[2], sizeof(double));
						memcpy(&value_d2, &op[2 + sizeof(double)], sizeof(double));
						slot = *read_indirected;
						if(slot >= enum_count)
							slot = 0;
						marshal_generated_conversion_read_real(&pointer[(size_t)slot << shift], write_indirected, conversion, size, value_d, value_d2);
					}
					op += 1 + sizeof(double) + sizeof(double);
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_CONVERT_UNORDERD_ENUM_TO_NUMBER_TO:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - MARSHAL_OP_CONVERT_UNORDERD_ENUM_TO_NUMBER_TO\n");
#endif
					if(read_indirected != NULL &&
						(pointer = marshal_handle_parse_enum_find(to, (((MarshalTypeID)*op) << 2) + MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD)) != NULL)
					{
						MarshalTypeID enum_value_type;
						size_t shift, enum_count;
						enum_value_type = MARSHAL_PACK_ENUM_UNORDERD_VALUE_TYPE_GET(pointer);
						enum_count = MARSHAL_PACK_ENUM_COUNT_GET(pointer);
						shift = marshal_type_shift[enum_value_type];
						pointer = MARSHAL_PACK_ENUM_UNORDERD_NAME_VALUE_ARRAY(pointer);
						conversion = (enum_value_type << 4) | enum_value_type;
						memcpy(&value_d, &op[1], sizeof(double));
						memcpy(&value_d2, &op[1 + sizeof(double)], sizeof(double));
						slot = *read_indirected;
						if(slot >= enum_count)
							slot = 0;
						marshal_generated_conversion_read_real(&pointer[(size_t)slot << shift], write_indirected, conversion, size, value_d, value_d2);
					}
					op += sizeof(double) + sizeof(double);
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_CONVERT_NUMBER_TO_SLOT_FROM:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - MARSHAL_OP_CONVERT_NUMBER_TO_SLOT_FROM\n");
#endif
					if(read_indirected != NULL && 
						(pointer = marshal_handle_parse_enum_find(from, (((MarshalTypeID)*op) << 2) + MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD)) != NULL)
					{
						double array[256], test, delta, best;
						MarshalTypeID enum_value_type;
						size_t shift, enum_count;
						enum_value_type = MARSHAL_PACK_ENUM_UNORDERD_VALUE_TYPE_GET(pointer);
						enum_count = MARSHAL_PACK_ENUM_COUNT_GET(pointer);
						shift = marshal_type_shift[enum_value_type];
						pointer = MARSHAL_PACK_ENUM_UNORDERD_NAME_VALUE_ARRAY(pointer);
						memcpy(&value_d, &op[1], sizeof(double));
						memcpy(&value_d2, &op[1 + sizeof(double)], sizeof(double));
						conversion = (MARSHAL_TYPE_REAL64 << 4) | enum_value_type;
						marshal_generated_conversion_real(pointer, (uint8*)array, conversion, enum_count, 1, 0);
						marshal_generated_conversion_real(read_indirected, (uint8*)&test, conversion, 1, value_d, value_d2);
						slot = 0;
						best = (*array - test);
						if(best < 0)
							best = -best;
						for(j = 0; j < enum_count; j++)
						{
							delta = (array[j] - test);
							if(delta < 0)
								delta = -delta;
							if(delta < best)
							{
								best = delta;
								slot = j;
							}
						}
						read_indirected = &slot;
					}
					op += 1 + sizeof(double) + sizeof(double);
				break;
				case MARSHAL_OP_CONVERT_NUMBER_TO_SLOT_TO:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - MARSHAL_OP_CONVERT_NUMBER_TO_SLOT_TO\n");
#endif
					if(read_indirected != NULL &&
						(pointer = marshal_handle_parse_enum_find(to, (((MarshalTypeID)*op) << 2) + MARSHAL_TYPE_CUSTOM_ID_START + MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD)) != NULL)
					{
						double array[256], test, delta, best;
						MarshalTypeID enum_value_type;
						size_t shift, enum_count;
						enum_value_type = MARSHAL_PACK_ENUM_UNORDERD_VALUE_TYPE_GET(pointer);
						enum_count = MARSHAL_PACK_ENUM_COUNT_GET(pointer);
						shift = marshal_type_shift[enum_value_type];
						pointer = MARSHAL_PACK_ENUM_UNORDERD_NAME_VALUE_ARRAY(pointer);
						memcpy(&value_d, &op[2], sizeof(double));
						memcpy(&value_d2, &op[2 + sizeof(double)], sizeof(double));
						conversion = (MARSHAL_TYPE_REAL64 << 4) | enum_value_type;
						marshal_generated_conversion_real(pointer, (uint8*)array, conversion, enum_count, 1, 0);
						conversion = (MARSHAL_TYPE_REAL64 << 4) | op[1];
						marshal_generated_conversion_real(read_indirected, (uint8*)&test, conversion, 1, value_d, value_d2);
						slot = 0;
						best = (*array - test);
						if(best < 0)
							best = -best;
						for(j = 0; j < enum_count; j++)
						{
							delta = (array[j] - test);
							if(delta < 0)
								delta = -delta;
							if(delta < best)
							{
								best = delta;
								slot = j;
							}
						}
						if(read_indirected == read)
							read += marshal_type_size[op[1]];
						read_indirected = &slot;
					}
					op += 1 + 1 + sizeof(double) + sizeof(double);
				break;
				case MARSHAL_OP_CONVERT_INTEGER_TO_SLOT:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - MARSHAL_OP_CONVERT_INTEGER_TO_SLOT\n");
#endif
					{
						int integer;
						memcpy(&integer, read_indirected, sizeof(int));
						if(integer < 0 || integer > 255)
							integer = 0;
						slot = integer;
						read_indirected = &slot;
					}
				break;
				case MARSHAL_OP_CONVERT_TEXT_TO_SLOT :
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - MARSHAL_OP_CONVERT_TEXT_TO_SLOT\n");
#endif
					{
						memcpy(&u16, op, sizeof(uint16));
						pointer = marshal_handle_parse_enum_find(to, u16);
						if(pointer != NULL)
							slot = marshal_pack_enum_enum_slot_lookup(pointer, (char*)read_indirected);
						else
							slot = 0;
						read_indirected = &slot;
					}
				break;
				case MARSHAL_OP_MEMCPY_NULL_TERMINATED:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - MEMCPY_NULL_TERMINATED %u\n", size);
#endif
					if(read_indirected != NULL)
					{
						memcpy(write_indirected, read_indirected, alloc_size);
						write_indirected[alloc_size - 1] = '\0';
					}
					if(write_indirected == write)
						write += set_size_to;
					if(read_indirected == read)
						read += set_size_from;
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
					break;
				case MARSHAL_OP_MEMCPY_1X:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - MEMCPY %u\n", size);
#endif
					if(read_indirected != NULL)
						memcpy(write_indirected, read_indirected, size);
					if(write_indirected == write)
						write += set_size_to;
					if(read_indirected == read)
						read += set_size_from;
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_MEMCPY_2X:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - MEMCPY %u x2\n", size);
#endif

					if(read_indirected != NULL)
					{
						size <<= 1;
						memcpy(write_indirected, read_indirected, size);
					}
					if(write_indirected == write)
						write += set_size_to << 1;
					if(read_indirected == read)
						read += set_size_from << 1;
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_MEMCPY_4X:
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - MEMCPY %u x4\n", size);
#endif
					if(read_indirected != NULL)
					{
						size <<= 2;
						memcpy(write_indirected, read_indirected, size);
					}
					if(write_indirected == write)
						write += set_size_to << 2;
					if(read_indirected == read)
						read += set_size_from << 2;
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_MEMCPY_8X :
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - MEMCPY %u x8\n", size);
#endif
					if(read_indirected != NULL)
					{
						size <<= 3;
						memcpy(write_indirected, read_indirected, size);
					}
					if(write_indirected == write)
						write += set_size_to << 3;
					if(read_indirected == read)
						read += set_size_from << 3;
					from_type = to_type = fold_count = 0;
					read_indirected = read;
					write_indirected = write;
					set_size_to = set_size_from = size = alloc_size = folds[0] = 1;
				break;
				case MARSHAL_OP_MEMSET :
					i = *op++;
					memcpy(&i32, op, sizeof(int32));
					op += sizeof(int32);
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - MARSHAL_OP_MEMSET  offset %i length %u\n", i32, i);
#endif
					if(write_indirected != NULL)
						memcpy(&write_indirected[i32], op, i);
					op += sizeof(uint64);
				break;
				case MARSHAL_OP_JUMP :
					memcpy(&u32, op, sizeof(uint32));
					op += sizeof(uint32);
					op += u32;
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - MARSHAL_OP_JUMP %u \n", u32);
#endif
				break;
				case MARSHAL_OP_DEBUG_OFFSET :

					memcpy(&lookup_offset, op, sizeof(size_t));
					op += sizeof(size_t);
					if(lookup_offset != read - read_base)
					{
						printf(" - DEBUG_OFFSET ");
						printf(" from %u %u", (uint)lookup_offset, (uint)(read - read_base));
						printf("\nMarshal Error! offset out of sync with expectation\n");
					}
					memcpy(&lookup_offset, op, sizeof(size_t));
					op += sizeof(size_t);

#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - DEBUG_OFFSET ");
					printf(" to %u %u\n", lookup_offset, write - write_base);
#endif
					if(lookup_offset != write - write_base)
					{
						printf(" - DEBUG_OFFSET ");
						printf(" to %u %u\n", (uint)lookup_offset, (uint)(write - write_base));
						printf("Marshal Error! offset out of sync with expectation\n");
					}
				break;
				case MARSHAL_OP_CONVERT_ENUM_TO_ENUM :
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
					printf(" - MARSHAL_OP_CONVERT_ENUM_TO_ENUM:\n");
#endif
					size = *op;
					if(*read_indirected < *op)
						slot = op[*read_indirected + 1];
					else
						slot = 0;
					if(read_indirected == read)
						read++;
					read_indirected = &slot;
					op += (size_t)(*op) + 1;
				break;
				case MARSHAL_OP_MEMSET_INIT :
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
				printf(" - MARSHAL_OP_MEMSET_INIT :\n");
#endif
					value = (uint64)op[0];
					op += 2;
					switch(op[-1])
					{
						case 0 :
							for(i = 0; i < value; i++)
							{
								memcpy(&write[op[0]], &op[2], (size_t)op[1] + 1);
								op += op[sizeof(uint8)] + 1 + sizeof(uint8) + 1;
							}
						break; 
						case 1 :
							for(i = 0; i < value; i++)
							{
								memcpy(&u16, &op[2], sizeof(u16));
								memcpy(&write[u16], &op[sizeof(u16) + 1], (size_t)op[sizeof(u16)] + 1);
								op += (size_t)op[sizeof(u16)] + 1 + sizeof(u16) + 1;
							}
						break;
						case 2 :
							for(i = 0; i < value; i++)
							{
								memcpy(&u32, &op[2], sizeof(u32));
								memcpy(&write[u32], &op[sizeof(u32) + 1], (size_t)op[sizeof(u32)] + 1);
								op += (size_t)op[sizeof(u32)] + 1 + sizeof(u32) + 1;
							}
						break;
					}
				break;
				default :
					printf("Narshal ERROR: op %u unknown\n", *(--op));
				return FALSE;
			}
		}
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
		printf(" - END\n");
#endif
	}
#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
	printf("EXIT\n");
#endif
	return TRUE;
}


boolean marshal_transform_internal(void *cache, MarshalHandleHeader *from, MarshalHandleHeader *to, uint8 *from_buffer, uint8 *to_buffer)
{
	MarshalTransformAllocation *a, allocation_buffers[1024];
	uint i, alloctaion_count = 1;
	uint32 identifyer;
	a = allocation_buffers;
	a[0].pointer_from = from_buffer;
	if(a[0].pointer_from == NULL)
		a[0].pointer_from = marshal_allocation_get(from, MARSHAL_ALLOCATION_ROOT_ID, NULL, NULL, NULL, NULL);

	a[0].pointer_to = to_buffer;
	if(a[0].pointer_to == NULL)
		a[0].pointer_to = marshal_allocation_get(to, MARSHAL_ALLOCATION_ROOT_ID, NULL, NULL, NULL, NULL);

	a[0].identifyer = MARSHAL_TRANSFORM_HEADER + (1 << 31);
	a[0].allocation_id = MARSHAL_ALLOCATION_ROOT_ID;
	a[0].array = 1;
	for(i = 0; i < alloctaion_count; i++)
	{

#ifdef MARSHAL_PRINT_EXECUTION_DEBUG
		printf("Next Allocation \n ------------------------------\n");
#endif
		if(a[i].identifyer & (1 << 31))
		{
 			if(!mararshal_transform_execute_struct(from, to, 
												a[i].pointer_from,
												a[i].pointer_to, cache, 
												a[i].identifyer & ~(1 << 31), a[i].array, &a, &alloctaion_count))
			{
				break;
			}
		}
	}
	if(a != allocation_buffers)
		free(a);
	return i == alloctaion_count;
}


boolean marshal_transform(MarshalInstructionCache *cache, MarshalHandleHeader *from, MarshalHandleHeader *to, uint8 *from_buffer, uint8 *to_buffer)
{
	uint64 blocks[MARSHAL_HEADER_SIGNATURE_SIZE / sizeof(uint64)];
	uint i;
	uint8 byte;
	if(from->flags & MARSHAL_HF_INVALID_HEADER_SIGNATURE)
		marshal_handle_compute_header_signature(from);
	memcpy(blocks, cache, MARSHAL_HEADER_SIGNATURE_SIZE);
	if(from->header_signature.blocks[0] != blocks[0] || from->header_signature.blocks[1] != blocks[1])
		return FALSE;
	if(to->flags & MARSHAL_HF_INVALID_HEADER_SIGNATURE)
		marshal_handle_compute_header_signature(to);
	memcpy(blocks, &((uint8 *)cache)[MARSHAL_HEADER_SIGNATURE_SIZE], MARSHAL_HEADER_SIGNATURE_SIZE);
	if(to->header_signature.blocks[0] != blocks[0] || to->header_signature.blocks[1] != blocks[1])
		return FALSE;
	if(((uint8 *)cache)[MARSHAL_HEADER_SIGNATURE_SIZE * 2] != ((from_buffer != NULL) | ((to_buffer != NULL) << 1)))
		return FALSE;
	return marshal_transform_internal(cache, from, to, from_buffer, to_buffer);
}