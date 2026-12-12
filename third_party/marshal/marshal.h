/*
Copyright (C) 2025 by Eskil Steenberg Hald eskil at quelsolaar dot com

Permission to use, copy, modify, and/or distribute this software for any purpose with or without fee is hereby granted.

THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR PERFORMANCE OF THIS SOFTWARE.
*/

#include "dependable_c.h"
#if defined(DEBUG) || defined(_DEBUG)
#define MARSHAL_DEBUG
//#include "forge_memory_debugger.h"
#endif
#if !defined(boolean)
typedef uint8 boolean;
#endif
#if !defined(uint)
typedef unsigned int uint;
#endif
#if !defined(EOF) /* se if stdio is not included*/
typedef void FILE;
#endif
#if !defined(FALSE)
#define FALSE 0
#endif
#if !defined(TRUE)
#define TRUE !FALSE
#endif

#if defined(_MSC_VER) /* configure warings of Visual studio */
#define _CRT_SECURE_NO_WARNINGS
#pragma warning(disable:4996)
#pragma warning(disable:4703)
#pragma warning(disable:4996)
#pragma warning(disable:4305)
#pragma warning(disable:4244)
#pragma warning(disable:4101)
#pragma warning(error:4013)
#pragma warning(error:4716)
#pragma warning(error:4554)
#pragma warning(error:4553)
#pragma warning(error:4334)
#pragma warning(error:4431)
#endif

/*
+ Add members.
+ Remove members.
+ Change members.
+ Access functions
- Build structure from source
- Translator from source.
  +Text
  +enums
  +Free
  -Storing in handle
  -Size compute
  -Merging.
  -Double free.
  +Default values
  -New text functions that allocate memory. Handles arrays of text too.


-enforce limitations on enum names

  -Micro marshal 
  +Redo code-gen
  +Big endian
  +integrate big endian 
  -Big endian Define.
  -Matching rules
  -Circular allocations.
  -Fixed layout.
  -Lots of utils.
  -Allocated length.
  -Memory modify.... ?
  -Allocator support
  -

  void -> use enum to match pointer types.
		memory bound pointers can be void sans * for embeded enums.
		structs can be embeded in Memory but must be indirection in Marshal.
fds
-

typedef struct{
	read_array;
	write_array;
	sizeof_allocate
	read offset
	write_offset
	read_stride
	write_stride
	struct{
		conversion_pair_array;
	}types[type]
	current_read pointer
	current_write pointer;	
}ComputeState;

instructions:
add/mult/subtract/divide
type: 16
read / write
clear
allocate


Format changes:
+	Structs needs units	
	Make sure pointers cant be vectors.
	Add Unions as a list of types.
	Create "AnyNumber" type. Void -> any number?
	Remove pointer vectors
	Remove Void pointer.
	get rid of type arrays?, with the exception of strings.
	make pointers implicit.
	Vector 0 == pointer?


	+Remove orderd /unorderd enum.
	+Union API
	-Replace Enum.
	+Replace Union.
	+add tiny jump table.
	-Cleanup functions
	+Allocation folds
	+Remove pointers.

	+Add memory reclaim.
	+New iteration APIs
	+Add unit to structs.
	-Fix unit functions.
	-Add new parameter.
	-Fix text field length.
	
Transform implementations:
	+Size
	+Set size
	+allocations.
	+Marshal
	+Linking

	+Dimensions
	+Writeback of lengths
	+Expressions
	-Limit by write back lengths
	-Allocation fail
	-initializations.
	+Text
	+Numbers to text conversion.
	+orderd enums
	+unorderd enums
	-Unions
	-flexible array members
	+Linked lists.
	-Modifyable handle with read only base.
	+Fix instruction allocation

More to do:	
	-fix a shortcurt system for units
	+marshal_member_skip_sizeof
	-marshal_member_pack should take a struct pointer
	-Fix so that we dont look for next pointer id unless we have to.
	-Optimize if inserts are after base and there is more allocated base memory

Pre-SBC
	See where we are.
	Build slides code.
	+Create some sort of storage
	+Fix un orderd enums
	plugin interface.
	visualization
	Better text boxes.
	+Better transform API wrappers.

	search
	+header hash


Enum conversion rules:

	enum to enum: compare names, if no comparasion exists convert form slot to slot, if slot not availabel choose first slot.
	text to enum: compare names, if no comparasion exists choose first slot.
	Memory enum to number: convert the number.
	Memory enum to enum: convert the number to slot, then try to match name, if no name match find closest value.
	enum to number: convert the slot/number to the value.
	number to orderd enum: convert the number to integer, then slot, if out of range choose first slot. 
	number to integer enum; convert to enum nearest number lower or equal to integer value.
	number to real enum; convert to enum nearest number.



Optimizations:

	-Various offset functions
		-sizes
		-allignments.
	-All in one converts
	-All in one malloc.
	Benchmark!
	



 */


/* -------------------- M A R S H A L -------------------------- */

/* Marshal is a library for generic data storage with many powerfull features.

Marshal lets you data in highly efficient manner, that can very quiclky be read from and to disk or network. The internal data storage 
of Marshal is always serialized, and all access reads the serialized data directly. This means that yu can have a large data structure, on
disk, and acessing it and modifying it without unserializing and then serializing the data back to disk. If you want to change a value, 
marshal will find that value where it resides and modify it where it is. This is especialy useful for memory mapped files.

Marshal also avoids allocations at all cost, and often marshal data structures can be created changes and expanded within a single 
allocation.

Marshal lets yu store a range of different data types, but is also able to convert between them. This means that in order to access data 
you do not need matching types. This makes Marshal very good at storing evolving data formats where you need to be able to load older data, 
while also saving new data types.

Marshals data is stored in two sections: descriptions of the data being stored (equivalent to Cs typedefs) and then allocations of said 
typedefs. Allocations can contain eiter any of Marshals built in types, or user defined structs or enums. The ability to define a schema, 
and then separatly create data in that schema, is very powerful, because it means that a service can use the schema to describe its 
capabilities and then request that data. Structs can contain references to other allocations, similar to pointers.

Structs are specificzly designed so that it is possible to create human usable interfaces for them. This is why members can have defined, 
units giving meta data about the type, default values, and human readable comments (for things like tool tips)

All data storages contain a special struct and a coresponding allocation, known as the root allocation. They always have the same allocation
ID (MARSHAL_ALLOCATION_ROOT_ID) and the same type id (MARSHAL_TYPE_ROOT_STRUCT). This struct can be used as a key value store or as the root 
of a larger data structure referencing other allocations.

Because Marshal stores data in a similar (although somewhat restricted) way to C, Marshal is able to automaticly convert serialized data, 
from and to C structures.

*/



/* ----------- Types ------------ */
/* All data types have an id assosiated with them. All types with ids lower than MARSHAL_TYPE_END_OF_KNOWN are pre-defined.
(The system is designed so that additional types can be added whille keeping legacey implemenattions compatible) Users can
define their own type like, Structs and Enums too. 
*/



typedef enum{
		MARSHAL_TYPE_INT8 = 0, /* Signed integers */
		MARSHAL_TYPE_INT16 = 1,
		MARSHAL_TYPE_INT32 = 2,
		MARSHAL_TYPE_INT64 = 3,
		MARSHAL_TYPE_UINT8 = 4, /* Unsigned integers*/
		MARSHAL_TYPE_UINT16 = 5,
		MARSHAL_TYPE_UINT32 = 6,
		MARSHAL_TYPE_UINT64 = 7,
		MARSHAL_TYPE_END_OF_INTEGERS = (MARSHAL_TYPE_UINT64 + 1),
		MARSHAL_TYPE_BOUND_UINT8 = 8, /* bound values are integer representations of 0 - 1. Usefull for things like colors. */
		MARSHAL_TYPE_BOUND_UINT16 = 9,
		MARSHAL_TYPE_BOUND_UINT32 = 10,
		MARSHAL_TYPE_BOUND_UINT64 = 11,
		MARSHAL_TYPE_REAL16 = 12, /* Floating point values */
		MARSHAL_TYPE_REAL32 = 13,
		MARSHAL_TYPE_REAL64 = 14,
		MARSHAL_TYPE_BOOLEAN = 15, /* True or false values. Stored as bytes */
		MARSHAL_TYPE_TEXT = 16, /* Null terminated C strings */
		MARSHAL_TYPE_ID = 17, /* Cintent ID checksums. For future expansion. */
		MARSHAL_TYPE_POINTER_NUMBER = 18, /* A pointer to anything that can be converted to a numbers (numbers and enums)*/
		MARSHAL_TYPE_POINTER_TEXT = 19, /* A pointer to anything that can be converted to text (numbers, text and enums) */
		MARSHAL_TYPE_END_OF_NUMBERS = (MARSHAL_TYPE_BOOLEAN + 1), // Yes we consider booleans numbers
		MARSHAL_TYPE_END_OF_KNOWN = (MARSHAL_TYPE_POINTER_TEXT + 1)
}MarshalType;

extern char *marshal_type_c_names[64]; /* The correcponding C type name of each MarshalType*/
extern char *marshal_type_names[64]; /* The correcponding type name of each MarshalType*/
extern char *marshal_type_enum_names[MARSHAL_TYPE_END_OF_KNOWN]; /* Null terminated strings of the above Enum. */

typedef uint32 MarshalTypeID; /* types are stored using 32 bit values but only 10bits are used.*/

extern uint16 marshal_float32_to_float16(float value); /* function for converting from a 32 bit float to a 16bit floating point number stored in a C 16bit unsigned integer */
extern float marshal_float16_to_float32(uint16 value); /* function for converting from a 16 bit floating point number stored in a C 16bit unsigned integer to a 32bit float */


/* User defined custom types have ids starting after MARSHAL_TYPE_CUSTOM_ID_START. The lowest 2 bits indicate if the
custome type is a, struct, unorderd enum ,*/


typedef enum{
	MARSHAL_TYPE_CUSTOM_ID_OFFSET_STRUCT = 0,
	MARSHAL_TYPE_CUSTOM_ID_OFFSET_UNION  = 1,
	MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD = 2,
	MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD = 3,
	MARSHAL_TYPE_CUSTOM_ID_FUTURE_EXTENTION_4 = 4,
	MARSHAL_TYPE_CUSTOM_ID_FUTURE_EXTENTION_5 = 5,
	MARSHAL_TYPE_CUSTOM_ID_FUTURE_EXTENTION_6 = 6,
	MARSHAL_TYPE_CUSTOM_ID_FUTURE_EXTENTION_7 = 7,
	MARSHAL_TYPE_CUSTOM_ID_COUNT = 8,
}MarshalTypeCusomCategoryOffset;

#define MARSHAL_TYPE_CUSTOM_ID_START 64 /**/
#define MARSHAL_TYPE_CUSTOM_ID_GAP MARSHAL_TYPE_CUSTOM_ID_COUNT /* ids of the same type have 4 id gap between them */
#define MARSHAL_TYPE_CUSTOM_ID_MASK (MARSHAL_TYPE_CUSTOM_ID_COUNT - 1) /* Mask for retriving the categry of custom type*/

/* Macro tests, to check if a type is of category */

#define MARSHAL_TYPE_IS_STRUCT(type) ((type) >= MARSHAL_TYPE_CUSTOM_ID_START && ((type) & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_STRUCT)
#define MARSHAL_TYPE_IS_UNION(type) ((type) > MARSHAL_TYPE_CUSTOM_ID_START && ((type) & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_UNION)
#define MARSHAL_TYPE_IS_ENUM(type) ((type) > MARSHAL_TYPE_CUSTOM_ID_START && ((type) & 2))
#define MARSHAL_TYPE_IS_ENUM_ORDERD(type) ((type) > MARSHAL_TYPE_CUSTOM_ID_START && ((type) & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_ORDERD)
#define MARSHAL_TYPE_IS_ENUM_UNORDERD(type) ((type) > MARSHAL_TYPE_CUSTOM_ID_START && ((type) & MARSHAL_TYPE_CUSTOM_ID_MASK) == MARSHAL_TYPE_CUSTOM_ID_OFFSET_ENUM_UNORDERD)
#define MARSHAL_TYPE_IS_POINTER(type) (((type) >= MARSHAL_TYPE_CUSTOM_ID_START && !((type) & 2)) || (type) == MARSHAL_TYPE_POINTER_NUMBER || (type) == MARSHAL_TYPE_POINTER_TEXT)
#define MARSHAL_TYPE_IS_NUMBER_TYPE_SIGNED(type) ((type) != MARSHAL_TYPE_BOOLEAN && ((type) < MARSHAL_TYPE_UINT8 || (type) > MARSHAL_TYPE_UINT64))
#define MARSHAL_TYPE_CAN_BE_VECTOR(type) ((type) <= MARSHAL_TYPE_TEXT)
#define MARSHAL_TYPE_IS_VALID_ALLOCATION_TYPE(type) ((type) >= MARSHAL_TYPE_CUSTOM_ID_START && (((type) & MARSHAL_TYPE_CUSTOM_ID_MASK) == 0) || (type) < MARSHAL_TYPE_END_OF_NUMBERS || (type) == MARSHAL_TYPE_TEXT)



/* Macro test that returns true if it is possible to convert from from_type to to_type */

#define MARSHAL_TYPES_ARE_CONVERTABLE(from_type, to_type)	(((from_type) == (to_type)) || \
															from_type == MARSHAL_TYPE_POINTER_NUMBER || \
															to_type == MARSHAL_TYPE_POINTER_NUMBER || \
															(((from_type) < MARSHAL_TYPE_END_OF_NUMBERS || MARSHAL_TYPE_IS_ENUM(from_type)) && \
															((to_type) <= MARSHAL_TYPE_TEXT || MARSHAL_TYPE_IS_ENUM(to_type))) || \
															(MARSHAL_TYPE_IS_STRUCT(from_type) && MARSHAL_TYPE_IS_STRUCT(to_type)))


#define MARSHAL_TYPE_ROOT_STRUCT MARSHAL_TYPE_CUSTOM_ID_START /* The root structure will always have the type MARSHAL_TYPE_ROOT_STRUCT */


typedef uint32 MarshalAllocationID; /* All allocations have IDs. They are 32 bits and are analogus to pointer, but can only reference the beginning of allocations */

#define MARSHAL_ALLOCATION_NULL 0 /* Allcation id 0 is reserved as a NULL reference*/
#define MARSHAL_ALLOCATION_ROOT_ID 1 /*The root data structure is always stored in allocation id MARSHAL_ALLOCATION_ROOT_ID */

/* Limits */

#define MARTIAL_LIMIT_STRUCT_TYPES ((1024 - MARSHAL_TYPE_CUSTOM_ID_START) / 4) /* you can have up to 240 structs, orderd enums and unorderd enums. */
#define MARTIAL_LIMIT_MEMBERS_OF_A_ENUM 256
#define MARSHAL_LIMIT_NAME_SIZE_MAX 64
#define MARSHAL_LIMIT_ALLOCATION_DIMENSIONS_FOLD_MAX 7
#define MARSHAL_LIMIT_MEMBERS_OF_A_UNION (256 - MARSHAL_LIMIT_NAME_SIZE_MAX + 4)

typedef enum{
	MARSHAL_VL_NONE, /* do not verify content */
	MARSHAL_VL_VERIFY, /* Verify and fail operation if verification fails, and write out an error message to stdout. */
	MARSHAL_VL_VERIFY_SILENT /* Verify and fail operatin if verification fails, but do not write out any error message */
}MarshalVerificationLevel;

typedef union{
	int8 int8_type[256];
	int16 int16_type[256];
	int32 int32_type[256];
	int64 int64_type[256];
	uint8 uint8_type[256];
	uint16 uint16_type[256];
	uint32 uint32_type[256];
	uint64 uint64_type[256];
	uint8 bound8_type[256];
	uint16 bound16_type[256];
	uint32 bound32_type[256];
	uint64 bound64_type[256];
	uint16 float16_type[256];
	float float32_type[256];
	double float64_type[256];
}MarshalEnumValueBuffer;

typedef union{
	int8 int8_type[2];
	int16 int16_type[2];
	int32 int32_type[2];
	int64 int64_type[2];
	uint8 uint8_type[2];
	uint16 uint16_type[2];
	uint32 uint32_type[2];
	uint64 uint64_type[2];
	uint16 float16_type[2];
	float float32_type[2];
	double float64_type[2];
}MarshalStructMemberRange;

typedef union{
	int8 int8_type[256];
	int16 int16_type[128];
	int32 int32_type[64];
	int64 int64_type[32];
	uint8 uint8_type[256];
	uint16 uint16_type[128];
	uint32 uint32_type[64];
	uint64 uint64_type[32];
	uint8 bound8_type[256];
	uint16 bound16_type[128];
	uint32 bound32_type[64];
	uint64 bound64_type[32];
	uint16 float16_type[128];
	float float32_type[64];
	double float64_type[32];
	char boolean_type[256];
	char text_string[256];
}MarshalStructMemberDefaults;

typedef struct{
	MarshalTypeID type; /* the type of the struct */
	boolean has_range;
	boolean has_default;
	uint32 unit; /* The unit stored in the member. See the unit API for details */
	uint32 vector; /* The vector of the type. The vector can at most be 2^16 / the size of the type */
	char *name; /* The name of the struct member. Must be at least 3 bytes long, and never longer than MARSHAL_LIMIT_NAME_SIZE_MAX */
	char *comment; /* Optional comment that describes the use of the struct member. Can never be longere than MARSHAL_MEMBER_COMMENT_SIZE_MAX */
	MarshalStructMemberRange range;
	MarshalStructMemberDefaults default_value; /* Optional pointer to a default value that describes the use of the struct member. can not be longer than MARSHAL_MEMBER_DEFAULT_VALUE_SIZE_MAX bytes, and must match vector in size. Indirections can not have default values. */
}MarshalStructMember;

#include "marshal_internal.h"

extern char 				*marshal_type_name(MarshalHandleHeader *h, MarshalTypeID type);
extern MarshalTypeID 		marshal_type_from_name(MarshalHandleHeader* h, char *name);
extern size_t				marshal_type_sizeof(MarshalHandleHeader *h, MarshalTypeID type); /* returns the size in bytes of a type in marshal. (pointers are 32bits, and enums are 8 bits)*/
extern size_t				marshal_memory_sizeof(MarshalHandleHeader *h, MarshalTypeID type, size_t *alignment); /* Returns the size in bytes in memory as expressed in C types with padding (pointers are the size of pointers on the platform, and unions are the size of ints) */

// typedef void MarshalHandleHeader;


/* ------- Handle management  ---------- */
/* A marshal handle is used to store data and the descrioption of the data. The data is stored in serialized form. This makes it extreamly fast to access the data, 
without the need of deserialization or serialization. Marshal is designed to minimize allocations, and therefor handles include a memory pools.

There are few variations of marshal handles:
   -Standard marshal data stores that include the description of the data and the data.
   -Marshal stores that do not contain the desctiption, but where an other description is given.
   -Marshal descriptions that stores the memory layout of C data structures. Unlike normal Marshal descriptors the have some limitations lifted.

Martial data stores that do contain data, can either be dynamic, meaning that the amount of data can be stored in them can be changed, or static ones where the 
layout, and therfor the size of the data is guaranteed to remain the same. Static latyouts enable Martial to operate directly on memory like memory mapped files, 
without the need of copying any data in to ram. 

When loading data, in to a marshal handle, you can choose to verify the data. Loading in data from untrusted sources, without verifying it is NOT safe. Once it has been loaded in,
Marshal assumes it is valid. Do NOT write applications that reads in marashal data from the internet without first verifying it.

*/


extern MarshalHandleHeader *marshal_handle_create_empty(size_t expected_size); /* creates an empty header to load with data or add data to incerementaly. Expected_size is the ammount of memory expected to be needed. */
extern MarshalHandleHeader *marshal_handle_create_root(size_t expected_size, char *root_name, uint8 unit, char *comment);
extern MarshalHandleHeader *marshal_handle_read_file(char *file_name, size_t expected_growth, MarshalVerificationLevel verify); /* Read in data and copy it to the buffer */
extern MarshalHandleHeader *marshal_handle_read_buffer(uint8 *buffer, size_t size, size_t expected_growth, MarshalVerificationLevel verify);
extern MarshalHandleHeader *marshal_handle_create_static(MarshalHandleHeader *stack_handle, uint8 *data, size_t size, MarshalVerificationLevel verify); /* create a static handle using user provided memory. Then handle can not be exetended or shrunk. The modifications will be mande directly in buffer */
extern uint8				*marshal_handle_pointer_get(MarshalHandleHeader *h, size_t max_size); /* get a pionter that you can serialize to. you must a call marshal_handle_pointer_return when done. only then can the handle be used. Should only be used to avoid allocating memory to load data in to the handle. Loading with a pointer creates a faster data structure if you do do expanding content.*/
extern int					marshal_handle_pointer_return(MarshalHandleHeader *h, size_t final_size, MarshalVerificationLevel verify); /* return the pointer */

extern void					marshal_handle_free(MarshalHandleHeader *h); /* free a handle not created with marshal_handle_create_static.*/

extern boolean				marshal_handle_updated(MarshalHandleHeader *h, boolean reset, boolean header, boolean data); /* returns true if the selected portion of th handle has beeen updated. reset, resets the handle so that calling the functyion again will not return true. "header" includes changes to the header portion of the handle, "data" includes changes to the data portion of the handle */

/* ------- Serialize ------------ */

extern size_t				marshal_handle_write_buffer_size(MarshalHandleHeader *h); /* get the size fo the serialized buffer */
extern void					marshal_handle_write_buffer(MarshalHandleHeader *h, uint8 *data); /* Write out the content of to a serialized buffere. you must call marshal_handle_write_buffer_size first to make sure you have enough space. */

extern boolean				marshal_handle_write_function(MarshalHandleHeader *h, boolean (*func)(uint8 *data, size_t progress, size_t size, void *user), void *user); /* Inrementaly call the function pointer with pointers to the serialized data. Return FALSE form the function pointer to stop the process. The fucntion will return tru if all data was serialized without stoping */
extern boolean				marshal_handle_write_to_file(MarshalHandleHeader *h, char *file_name); /* Write the content of a handle to a file. */
extern boolean				marshal_handle_write_to_handle(MarshalHandleHeader *h, FILE *handle); /* Write the content of a handle in to a <stdio.h> file handle. */

extern void					marshal_print(MarshalHandleHeader *h, FILE *output, boolean strict_c_only); /* Print the content of a handle to standard out in a human readable form. Useful for debugging. The syntax of the utput will be C-like. By enabeling strict_c_only, any information that cant be expressed using standard C89 syntax will be omitted.*/

/* ------- Micro Marshal ------------ */

extern boolean				marshal_micro_gen(MarshalHandleHeader *h, char *file_name, char *header_file_name, char *prefix, boolean pack, boolean unpack, boolean not_litte_endian);

/* ------- Parser ------------ */

extern MarshalHandleHeader	*marshal_parser_from_c_code(char *string, size_t expected_data_size, boolean memory_layout);

/* ------- Transforms --------- */


typedef uint8 MarshalInstructionCache;

extern void					*marshal_transform_create(MarshalHandleHeader *from, MarshalHandleHeader *to, boolean from_memory_layout, boolean to_memory_layout);
extern void					marshal_transform_destroy(MarshalInstructionCache *cache);
extern boolean				marshal_transform(MarshalInstructionCache *cache, MarshalHandleHeader *from, MarshalHandleHeader *to, uint8 *from_buffer, uint8 *to_buffer);


extern MarshalHandleHeader *marshal_transform_memory_to_marshal(char *layout, void *input_memory);
extern boolean				marshal_transform_marshal_to_memory(MarshalHandleHeader *from, char *output_layout, void *output_memory);


/* ------- Units  ------------ */


typedef enum{
	MARSHAL_STRUCT_UNIT_NONE,
	MARSHAL_STRUCT_UNIT_PERSON,
	MARSHAL_STRUCT_UNIT_PRIVATE_MESSAGE,
	MARSHAL_STRUCT_UNIT_PUBLIC_MESSAGE,
	MARSHAL_STRUCT_UNIT_IMAGE,
	MARSHAL_STRUCT_UNIT_PHOTO,
	MARSHAL_STRUCT_UNIT_SOUND,
	MARSHAL_STRUCT_UNIT_MUSIC,
	MARSHAL_STRUCT_UNIT_VIDEO,
	MARSHAL_STRUCT_UNIT_DOCUMKENT,
	MARSHAL_STRUCT_UNIT_METADATA,
	MARSHAL_STRUCT_UNIT_DEFINED_COUNT
}MarshalStructUnitsDefined;

typedef enum{
	MARSHAL_MEMBER_UNIT_NONE,
	MARSHAL_MEMBER_UNIT_DATE,
	MARSHAL_MEMBER_UNIT_TIME_OF_DAY,
	MARSHAL_MEMBER_UNIT_NAME,
	MARSHAL_MEMBER_UNIT_SUBJECT,
	MARSHAL_MEMBER_UNIT_AUTHOR,
	MARSHAL_MEMBER_UNIT_PUBLISHER,
	MARSHAL_MEMBER_UNIT_SOURCE,
	MARSHAL_MEMBER_UNIT_LANUAGE,
	MARSHAL_MEMBER_UNIT_TAG,
	MARSHAL_MEMBER_UNIT_CONTENT,
	MARSHAL_MEMBER_UNIT_URL,
	MARSHAL_MEMBER_UNIT_EMAIL_ADDRESS,
	MARSHAL_MEMBER_UNIT_FILE_PATH,
	MARSHAL_MEMBER_UNIT_RATING,
	MARSHAL_MEMBER_UNIT_MESSAGE_TEXT,
	MARSHAL_MEMBER_UNIT_MATRIX,
	MARSHAL_MEMBER_UNIT_MARKDOWN,
	MARSHAL_MEMBER_UNIT_IMAGE,
	MARSHAL_MEMBER_UNIT_RGBS_RED,
	MARSHAL_MEMBER_UNIT_RGBS_GREEN,
	MARSHAL_MEMBER_UNIT_RGBS_BLUE,
	MARSHAL_MEMBER_UNIT_ALPHA,
	MARSHAL_MEMBER_UNIT_ACES_RED,
	MARSHAL_MEMBER_UNIT_ACES_GREEN,
	MARSHAL_MEMBER_UNIT_ACES_BLUE,
	MARSHAL_MEMBER_UNIT_SOUND_SAMPLES,
	MARSHAL_MEMBER_UNIT_DEFINED_COUNT
}MarshalMemberUnitsDefined;



#define MARSHAL_UNIT_BUFFER_SIZE MARSHAL_LIMIT_NAME_SIZE_MAX /* buffer that is needed to write out dynamic unit types */

extern uint8				marshal_units_struct_text_to_unit(char *text);
extern char					*marshal_units_struct_unit_to_text_return(uint8 unit);
extern boolean				marshal_units_struct_unit_to_text_buffer(uint8 unit, char buffer[MARSHAL_UNIT_BUFFER_SIZE], boolean asci_only);

extern char					*marshal_units_member_unit_to_text_return(uint32 unit, char buffer[MARSHAL_UNIT_BUFFER_SIZE], boolean asci_only, boolean replace_white_space);
extern boolean				marshal_units_member_unit_to_text_buffer(uint32 unit, char buffer[MARSHAL_UNIT_BUFFER_SIZE], boolean asci_only);
extern uint32				marshal_units_member_text_to_unit(char *text);

/* ------- Structs  ---------- */

/*  Members of structs */

#define MARSHAL_MEMBER_COMMENT_SIZE_MAX 256 /* Maximum number of bytes that can be used to store the comment of a struct member (inluding null termination) */
#define MARSHAL_MEMBER_DEFAULT_VALUE_SIZE_MAX 256 /* Maximum number of bytes that can be used to store the default value of a struct member */






typedef uint8 * MarshalStructMembersHandle;

extern MarshalTypeID		marshal_struct_allocate(MarshalHandleHeader *h, char *struct_name, char *struct_comment, uint8 struct_unit, uint member_count, MarshalStructMember *members); /* Creats a new struct description. */

extern boolean				marshal_struct_get(MarshalHandleHeader *h, MarshalTypeID id, char **struct_name, char **struct_comment, uint8 *struct_unit, size_t *size_of, uint *member_count, MarshalStructMembersHandle *struct_member_handle);
extern MarshalTypeID		marshal_struct_iterator(MarshalHandleHeader *h, size_t *offset, char **struct_name, char **struct_comment, size_t *size_of, uint8 *struct_unit, uint *member_count, MarshalStructMembersHandle *struct_member_handle);
extern void					marshal_struct_members(MarshalStructMembersHandle member_handle, MarshalStructMember *members, uint member_buffer_size, uint member_buffer_start);

extern boolean				marshal_struct_header_redefine(MarshalHandleHeader *h, MarshalTypeID id, char *struct_name, char *struct_comment, uint8 struct_unit);
extern void					marshal_struct_destroy(MarshalHandleHeader *h, MarshalTypeID id); /* Destroys a struct descriptor and all allocations depending on it */

extern boolean				marshal_struct_member_add(MarshalHandleHeader *h, MarshalTypeID struct_type_id, MarshalTypeID type,
																										uint32 unit,
																										uint32 vector,
																										char *name,
																										char *comment,
																										MarshalStructMemberRange *range,
																										MarshalStructMemberDefaults *default_value); /* Creates a new member to a struct, and expands all allocations uning this struct definition to make room for the new data. */

extern boolean				marshal_struct_member_adds(MarshalHandleHeader *h, MarshalTypeID struct_type_id, MarshalStructMember *members); /* Creates a new member to a struct, and expands all allocations uning this struct definition to make room for the new data. */
extern boolean				marshal_struct_member_remove(MarshalHandleHeader *h, MarshalTypeID struct_id, uint by_member_id, char *by_name);


extern boolean				marshal_struct_member_redefine(MarshalHandleHeader *h, MarshalTypeID struct_type_id,  uint by_member_id,
																										char *by_name, 
																										MarshalTypeID type,
																										uint32 unit,
																										uint32 vector,
																										char *name,
																										char *comment,
																										MarshalStructMemberRange *range,
																										MarshalStructMemberDefaults *default_value); /* Changes the prperties of a member of s struct. This fucntion will retain existing data and convert it to the new type if possible. */

extern boolean				marshal_struct_member_redefines(MarshalHandleHeader *h, MarshalTypeID struct_id, uint by_member_id,
																										char *by_name,
																										MarshalStructMember *member);


extern boolean				marshal_struct_member_lookup_by_name(MarshalHandleHeader *h, MarshalTypeID struct_type_id, char *name,
																										MarshalTypeID *type,
																										uint32 *unit,
																										uint32 *vector,																					
																										char **comment,
																										MarshalStructMemberRange *range,
																										MarshalStructMemberDefaults *default_value,
																										size_t *offset,
																										size_t *struct_size); /* Looks up all the properties of a particualar struct type, for named member. */

/*-------- Unions ----------- */


typedef uint8 * MarshalUnionMembersHandle;

extern MarshalTypeID		marshal_union_allocate(MarshalHandleHeader *h, char *name, uint member_count, MarshalTypeID *union_members);
extern MarshalUnionMembersHandle marshal_union_get(MarshalHandleHeader *h, MarshalTypeID id, char **name, uint *member_count);
extern MarshalUnionMembersHandle marshal_union_iterator(MarshalHandleHeader *h, size_t *offset, char **name, MarshalTypeID *type_id, uint *member_count);
extern uint					marshal_union_get_members(MarshalUnionMembersHandle handle, uint start, uint buffer_size, MarshalTypeID *out_buffer);
extern void					marshal_union_redefine(MarshalHandleHeader *h, MarshalTypeID id, char *name, uint member_count, MarshalTypeID union_members[MARSHAL_LIMIT_MEMBERS_OF_A_UNION]);
extern void					marshal_union_destroy(MarshalHandleHeader *h, MarshalTypeID id);

/* ------- Enums ---------- */

extern MarshalTypeID		marshal_enum_allocate(MarshalHandleHeader *h, char *name, uint count, char **enum_names, void *values, MarshalTypeID value_type); /* Creates a new Enum description. "valuse" are optional. If values is NULL, the enums will be sequentialy rderd starting with 0 */
extern void					marshal_enum_destroy(MarshalHandleHeader *h, MarshalTypeID id); /* Destroys a Enum descriptor, and all allocations and struct members of the type. */
extern uint					marshal_enum_get(MarshalHandleHeader *h, MarshalTypeID id, char **name, char *enum_names[256], MarshalTypeID *value_type, MarshalEnumValueBuffer *values); /* Looks up the description of an enum. The pointers to text will point in to the handle, and will be invalid, if the enum is deleted.*/

extern uint					marshal_enum_typed_get(MarshalHandleHeader *h, MarshalTypeID id, char **name, char *enum_names[256], MarshalTypeID value_type_requested, void *output_values);
extern MarshalTypeID		marshal_enum_iterator(MarshalHandleHeader *h, size_t *offset, char **name, uint *member_count, char *enum_names[256], MarshalTypeID *value_type);
extern void					marshal_enum_iterator_typed_values_get(MarshalHandleHeader *h, size_t *offset, MarshalTypeID value_type_requested, void *output_values);
extern MarshalTypeID		marshal_enum_replace(MarshalHandleHeader *h, MarshalTypeID id, char *name, uint count, char **enum_names, void *values, MarshalTypeID value_type);

/* ------- Allocations ---------- */

extern uint8				*marshal_allocation_allocate(MarshalHandleHeader *h, size_t array, MarshalTypeID type, MarshalAllocationID *allocation_id, uint32 dimensions[MARSHAL_LIMIT_ALLOCATION_DIMENSIONS_FOLD_MAX], uint dimension_fold_count, boolean initialize); /* creates a new allocation containging an "array" of the "type", and outputs the "allocation_id". The boolean initialize will set all valuses to their initialization values if the type is astruct, othewise to zeor or the first member of a unorderd enum. The funtion returns a pointer to the underlying packed, unaligned, data set.*/
extern uint8				*marshal_allocation_allocate_raw(MarshalHandleHeader *h, size_t content_size, MarshalTypeID type, MarshalAllocationID *allocation_id, uint32 dimensions[MARSHAL_LIMIT_ALLOCATION_DIMENSIONS_FOLD_MAX], uint dimension_fold_count); /* Same as marshal_allocation_allocate, but does not lookup the underlying data type to determine its size, so the user must know the size before hand. This is only usefull when you need extream perfomance and the size of the type is known (all types except structs have negligable size lookup time)*/
extern uint8				*marshal_allocation_reallocate(MarshalHandleHeader *h, size_t array_length, MarshalAllocationID allocation_id, boolean retain_content); /* Changes the array length of a struct. if "retain_content" is not set to TRUE, the content of the new allocation is undefined. */

extern boolean				marshal_allocation_free(MarshalHandleHeader *h, MarshalAllocationID allocation_id); /* Frees an allocation */
extern uint8				*marshal_allocation_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, size_t *content_size, MarshalTypeID *type, uint32 dimensions[MARSHAL_LIMIT_ALLOCATION_DIMENSIONS_FOLD_MAX], uint *dimension_fold_count); /* looks up the, "content_size" (array * type sizeof) and "type" of a allocation and returns a pointer directly to the underlying unaligned, packed data, or NULL if the allocation do not exist.*/
extern MarshalAllocationID	marshal_allocation_iterator(MarshalHandleHeader *h, size_t *offset, size_t *content_size, MarshalTypeID *type); /* A funtion that lets you iterate over all allocations in a handle, "offset" needs to be sset to zero the first time it is called, and the function will then update the offset to read the data. */

/* ------- Access  ---------- */

typedef enum{
	MARSHAL_ARC_SUCCESS,
	MARSHAL_ARC_SUCCESS_CREATED,
	MARSHAL_ARC_ERROR_ALLOCATION_NOT_AVAILABLE,
	MARSHAL_ARC_ERROR_NO_SUCH_STRUCT_MEMBER,
	MARSHAL_ARC_ERROR_ALLOCTION_IS_NOT_A_STRUCT,
	MARSHAL_ARC_ERROR_STRUCT_MEMBER_IS_NOT_A_POINTER,
	MARSHAL_ARC_ERROR_POINTER_NULL,	
	MARSHAL_ARC_ERROR_INVALID_POINTER,	
	MARSHAL_ARC_ERROR_ALLOCATION_FAILED,
	MARSHAL_ARC_ERROR_TYPE_CAN_NOT_BE_CONVERTED,
	MARSHAL_ARC_ERROR_INDEX_OUT_OF_BOUNDS,
	MARSHAL_ARC_ERROR_ENUM_NOT_FOUND,
	MARSHAL_ARC_ERROR_ENUM_VALUE_NOT_FOUND,
	MARSHAL_ARC_ERROR_ILLEGAL_TYPE,
	MARSHAL_ARC_ERROR_NO_STRING_BUFFER,
	MARSHAL_ARC_ERROR_HANDLE_WRITE_PROTECTED
}MarshalAccessReturnCode;


extern MarshalAccessReturnCode marshal_member_access_number(MarshalHandleHeader *h, char *member_name, MarshalAllocationID allocation_id, uint32 index, MarshalType type, uint32 vector, void *value, boolean write, MarshalStructMember *create);

extern MarshalAccessReturnCode marshal_member_access_write_text(MarshalHandleHeader *h, char *member_name, MarshalAllocationID allocation_id, uint32 index, char *string, MarshalStructMember *create);

extern MarshalAccessReturnCode marshal_member_access_read_text(MarshalHandleHeader *h, char *member_name, MarshalAllocationID allocation_id, uint32 index, char **output, char string_buffer[64]);

extern char						*marshal_member_access_allocate_text(MarshalHandleHeader *h, char *member_name, MarshalAllocationID allocation_id, uint32 index, size_t *return_buffer_size, MarshalAccessReturnCode *access_return_code);

extern MarshalAccessReturnCode marshal_member_access_pointer(MarshalHandleHeader *h, char *member_name, MarshalAllocationID allocation_id, uint32 index, MarshalType pointer_type, MarshalAllocationID *output_pointer_id, boolean write, MarshalStructMember *create);

extern MarshalAccessReturnCode marshal_member_access_enum_slot(MarshalHandleHeader *h, char *member_name, MarshalAllocationID allocation_id, uint32 index, MarshalType type, uint8 *value, boolean write, MarshalStructMember *create);


/*

any function with

	"_set" used for all funtions that set data to the handle.
	"_set" used for all funtions that reads out a value from a handle.
	"_root" the function will only operate on the root data structure, and therefore removes the need for an allocation parameter.
	"_create" if the function fails to find the member in the struct the member will be added.
	"_detailed" if the function creates a new member additional parameters are give to describe the members, unit, comment and defaut value
	"_vector" instead of reading a single value the function will read a vector of values.
	"_index" if the allocation is an array of values, the index type can be used to specify what offset in to the array should be accessed
	"_typed" for pointer access if the type of pointer is known, it can be given to reduce lookup time.
*/

/* Code generated by marshal_code_gen_access.c. Do not hand edit. */


extern MarshalAccessReturnCode	marshal_pointer_root_set(MarshalHandleHeader *h, char *name, MarshalAllocationID pointer_id);
extern MarshalAccessReturnCode	marshal_pointer_root_set_create(MarshalHandleHeader *h, char *name, MarshalAllocationID pointer_id);
extern MarshalAccessReturnCode	marshal_pointer_root_set_create_detailed(MarshalHandleHeader *h, char *name, MarshalAllocationID pointer_id, uint32 unit, char *comment);
extern MarshalAllocationID		marshal_pointer_root_get(MarshalHandleHeader *h, char *name, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_pointer_root_typed_set(MarshalHandleHeader *h, char *name, MarshalAllocationID pointer_id, MarshalType pointer_type);
extern MarshalAccessReturnCode	marshal_pointer_root_typed_set_create(MarshalHandleHeader *h, char *name, MarshalAllocationID pointer_id, MarshalType pointer_type);
extern MarshalAccessReturnCode	marshal_pointer_root_typed_set_create_detailed(MarshalHandleHeader *h, char *name, MarshalAllocationID pointer_id, MarshalType pointer_type, uint32 unit, char *comment);
extern MarshalAllocationID		marshal_pointer_root_typed_get(MarshalHandleHeader *h, char *name, MarshalType pointer_type, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_pointer_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, MarshalAllocationID pointer_id);
extern MarshalAccessReturnCode	marshal_pointer_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, MarshalAllocationID pointer_id);
extern MarshalAccessReturnCode	marshal_pointer_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, MarshalAllocationID pointer_id, uint32 unit, char *comment);
extern MarshalAllocationID		marshal_pointer_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_pointer_typed_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, MarshalAllocationID pointer_id, MarshalType pointer_type);
extern MarshalAccessReturnCode	marshal_pointer_typed_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, MarshalAllocationID pointer_id, MarshalType pointer_type);
extern MarshalAccessReturnCode	marshal_pointer_typed_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, MarshalAllocationID pointer_id, MarshalType pointer_type, uint32 unit, char *comment);
extern MarshalAllocationID		marshal_pointer_typed_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, MarshalType pointer_type, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_pointer_index_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, MarshalAllocationID pointer_id);
extern MarshalAccessReturnCode	marshal_pointer_index_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, MarshalAllocationID pointer_id);
extern MarshalAccessReturnCode	marshal_pointer_index_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, MarshalAllocationID pointer_id, uint32 unit, char *comment);
extern MarshalAllocationID		marshal_pointer_index_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_pointer_index_typed_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, MarshalAllocationID pointer_id, MarshalType pointer_type);
extern MarshalAccessReturnCode	marshal_pointer_index_typed_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, MarshalAllocationID pointer_id, MarshalType pointer_type);
extern MarshalAccessReturnCode	marshal_pointer_index_typed_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, MarshalAllocationID pointer_id, MarshalType pointer_type, uint32 unit, char *comment);
extern MarshalAllocationID		marshal_pointer_index_typed_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, MarshalType pointer_type, MarshalAccessReturnCode *optional_return_code);

extern MarshalAccessReturnCode	marshal_text_root_set(MarshalHandleHeader *h, char *name, char *text);
extern MarshalAccessReturnCode	marshal_text_root_set_create(MarshalHandleHeader *h, char *name, char *text);
extern MarshalAccessReturnCode	marshal_text_root_set_create_detailed(MarshalHandleHeader *h, char *name, char *text, uint32 unit, uint32 buffer_size, char *comment, char *default_text_string, boolean pointer);
extern char						*marshal_text_root_get(MarshalHandleHeader *h, char *name, char *default_text, MarshalAccessReturnCode *optional_return_code);
extern char						*marshal_text_root_get_create(MarshalHandleHeader *h, char *name, char *default_text, MarshalAccessReturnCode *optional_return_code);
extern char						*marshal_text_root_get_create_detailed(MarshalHandleHeader *h, char *name, char *default_text, uint32 unit, uint32 buffer_size, char *comment, char *default_text_string, boolean pointer, MarshalAccessReturnCode *optional_return_code);
extern char						*marshal_text_root_get_buffer(MarshalHandleHeader *h, char *name, char *default_text, char string_buffer[64], MarshalAccessReturnCode *optional_return_code);
extern char						*marshal_text_root_get_create_buffer(MarshalHandleHeader *h, char *name, char *default_text, char string_buffer[64], MarshalAccessReturnCode *optional_return_code);
extern char						*marshal_text_root_get_create_detailed_buffer(MarshalHandleHeader *h, char *name, char *default_text, char string_buffer[64], uint32 unit, uint32 buffer_size, char *comment, char *default_text_string, boolean pointer, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_text_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, char *text);
extern MarshalAccessReturnCode	marshal_text_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, char *text);
extern MarshalAccessReturnCode	marshal_text_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, char *text, uint32 unit, uint32 buffer_size, char *comment, char *default_text_string, boolean pointer);
extern char						*marshal_text_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, char *default_text, MarshalAccessReturnCode *optional_return_code);
extern char						*marshal_text_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, char *default_text, MarshalAccessReturnCode *optional_return_code);
extern char						*marshal_text_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, char *default_text, uint32 unit, uint32 buffer_size, char *comment, char *default_text_string, boolean pointer, MarshalAccessReturnCode *optional_return_code);
extern char						*marshal_text_get_buffer(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, char *default_text, char string_buffer[64], MarshalAccessReturnCode *optional_return_code);
extern char						*marshal_text_get_create_buffer(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, char *default_text, char string_buffer[64], MarshalAccessReturnCode *optional_return_code);
extern char						*marshal_text_get_create_detailed_buffer(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, char *default_text, char string_buffer[64], uint32 unit, uint32 buffer_size, char *comment, char *default_text_string, boolean pointer, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_text_index_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, char *text);
extern MarshalAccessReturnCode	marshal_text_index_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, char *text);
extern MarshalAccessReturnCode	marshal_text_index_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, char *text, uint32 unit, uint32 buffer_size, char *comment, char *default_text_string, boolean pointer);
extern char						*marshal_text_index_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, char *default_text, MarshalAccessReturnCode *optional_return_code);
extern char						*marshal_text_index_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, char *default_text, MarshalAccessReturnCode *optional_return_code);
extern char						*marshal_text_index_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, char *default_text, uint32 unit, uint32 buffer_size, char *comment, char *default_text_string, boolean pointer, MarshalAccessReturnCode *optional_return_code);
extern char						*marshal_text_index_get_buffer(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, char *default_text, char string_buffer[64], MarshalAccessReturnCode *optional_return_code);
extern char						*marshal_text_index_get_create_buffer(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, char *default_text, char string_buffer[64], MarshalAccessReturnCode *optional_return_code);
extern char						*marshal_text_index_get_create_detailed_buffer(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, char *default_text, char string_buffer[64], uint32 unit, uint32 buffer_size, char *comment, char *default_text_string, boolean pointer, MarshalAccessReturnCode *optional_return_code);

extern MarshalAccessReturnCode	marshal_enum_slot_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 slot);
extern MarshalAccessReturnCode	marshal_enum_slot_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 slot, MarshalTypeID type);
extern MarshalAccessReturnCode	marshal_enum_slot_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 slot, MarshalTypeID type, uint32 unit, char *comment, uint8 default_slot);
extern uint8					marshal_enum_slot_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, MarshalAccessReturnCode *optional_return_code);
extern uint8					marshal_enum_slot_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, MarshalTypeID type, MarshalAccessReturnCode *optional_return_code);
extern uint8					marshal_enum_slot_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, MarshalTypeID type, uint32 unit, char *comment, uint8 default_slot, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_enum_slot_index_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 slot);
extern MarshalAccessReturnCode	marshal_enum_slot_index_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 slot, MarshalTypeID type);
extern MarshalAccessReturnCode	marshal_enum_slot_index_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 slot, MarshalTypeID type, uint32 unit, char *comment, uint8 default_slot);
extern uint8					marshal_enum_slot_index_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, MarshalAccessReturnCode *optional_return_code);
extern uint8					marshal_enum_slot_index_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, MarshalTypeID type, MarshalAccessReturnCode *optional_return_code);
extern uint8					marshal_enum_slot_index_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, MarshalTypeID type, uint32 unit, char *comment, uint8 default_slot, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_enum_slot_root_set(MarshalHandleHeader *h, char *name, uint8 slot);
extern MarshalAccessReturnCode	marshal_enum_slot_root_set_create(MarshalHandleHeader *h, char *name, uint8 slot, MarshalTypeID type);
extern MarshalAccessReturnCode	marshal_enum_slot_root_set_create_detailed(MarshalHandleHeader *h, char *name, uint8 slot, MarshalTypeID type, uint32 unit, char *comment, uint8 default_slot);
extern uint8					marshal_enum_slot_root_get(MarshalHandleHeader *h, char *name, MarshalAccessReturnCode *optional_return_code);
extern uint8					marshal_enum_slot_root_get_create(MarshalHandleHeader *h, char *name, MarshalTypeID type, MarshalAccessReturnCode *optional_return_code);
extern uint8					marshal_enum_slot_root_get_create_detailed(MarshalHandleHeader *h, char *name, MarshalTypeID type, uint32 unit, char *comment, uint8 default_slot, MarshalAccessReturnCode *optional_return_code);

extern MarshalAccessReturnCode	marshal_int8_root_set(MarshalHandleHeader *h, char *name, int8 value);
extern int8						marshal_int8_root_get(MarshalHandleHeader *h, char *name, int8 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int8_root_set_create(MarshalHandleHeader *h, char *name, int8 value);
extern int8						marshal_int8_root_get_create(MarshalHandleHeader *h, char *name, int8 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int8_root_set_create_detailed(MarshalHandleHeader *h, char *name, int8 value, uint32 unit, char *comment, int8 *min_max_range, int8 *default_value);
extern int8						marshal_int8_root_get_create_detailed(MarshalHandleHeader *h, char *name, int8 default_return_value, uint32 unit, char *comment, int8 *min_max_range, int8 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int8_root_vector_set(MarshalHandleHeader *h, char *name, int8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int8_root_vector_get(MarshalHandleHeader *h, char *name, int8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int8_root_vector_set_create(MarshalHandleHeader *h, char *name, int8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int8_root_vector_get_create(MarshalHandleHeader *h, char *name, int8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int8_root_vector_set_create_detailed(MarshalHandleHeader *h, char *name, int8 *values, uint vector_length, uint32 unit, char *comment, int8 *min_max_range, int8 *default_value);
extern MarshalAccessReturnCode	marshal_int8_root_vector_get_create_detailed(MarshalHandleHeader *h, char *name, int8 *values, uint vector_length, uint32 unit, char *comment, int8 *min_max_range, int8 *default_value);
extern MarshalAccessReturnCode	marshal_int8_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int8 value);
extern int8						marshal_int8_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int8 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int8_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int8 value);
extern int8						marshal_int8_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int8 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int8_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int8 value, uint32 unit, char *comment, int8 *min_max_range, int8 *default_value);
extern int8						marshal_int8_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int8 default_return_value, uint32 unit, char *comment, int8 *min_max_range, int8 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int8_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int8_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int8_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int8_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int8_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int8 *values, uint vector_length, uint32 unit, char *comment, int8 *min_max_range, int8 *default_value);
extern MarshalAccessReturnCode	marshal_int8_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int8 *values, uint vector_length, uint32 unit, char *comment, int8 *min_max_range, int8 *default_value);
extern MarshalAccessReturnCode	marshal_int8_index_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int8 value);
extern int8						marshal_int8_index_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int8 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int8_index_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int8 value);
extern int8						marshal_int8_index_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int8 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int8_index_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int8 value, uint32 unit, char *comment, int8 *min_max_range, int8 *default_value);
extern int8						marshal_int8_index_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int8 default_return_value, uint32 unit, char *comment, int8 *min_max_range, int8 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int8_index_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int8_index_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int8_index_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int8_index_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int8_index_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int8 *values, uint vector_length, uint32 unit, char *comment, int8 *min_max_range, int8 *default_value);
extern MarshalAccessReturnCode	marshal_int8_index_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int8 *values, uint vector_length, uint32 unit, char *comment, int8 *min_max_range, int8 *default_value);

extern MarshalAccessReturnCode	marshal_int16_root_set(MarshalHandleHeader *h, char *name, int16 value);
extern int16					marshal_int16_root_get(MarshalHandleHeader *h, char *name, int16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int16_root_set_create(MarshalHandleHeader *h, char *name, int16 value);
extern int16					marshal_int16_root_get_create(MarshalHandleHeader *h, char *name, int16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int16_root_set_create_detailed(MarshalHandleHeader *h, char *name, int16 value, uint32 unit, char *comment, int16 *min_max_range, int16 *default_value);
extern int16					marshal_int16_root_get_create_detailed(MarshalHandleHeader *h, char *name, int16 default_return_value, uint32 unit, char *comment, int16 *min_max_range, int16 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int16_root_vector_set(MarshalHandleHeader *h, char *name, int16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int16_root_vector_get(MarshalHandleHeader *h, char *name, int16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int16_root_vector_set_create(MarshalHandleHeader *h, char *name, int16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int16_root_vector_get_create(MarshalHandleHeader *h, char *name, int16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int16_root_vector_set_create_detailed(MarshalHandleHeader *h, char *name, int16 *values, uint vector_length, uint32 unit, char *comment, int16 *min_max_range, int16 *default_value);
extern MarshalAccessReturnCode	marshal_int16_root_vector_get_create_detailed(MarshalHandleHeader *h, char *name, int16 *values, uint vector_length, uint32 unit, char *comment, int16 *min_max_range, int16 *default_value);
extern MarshalAccessReturnCode	marshal_int16_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int16 value);
extern int16					marshal_int16_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int16_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int16 value);
extern int16					marshal_int16_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int16_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int16 value, uint32 unit, char *comment, int16 *min_max_range, int16 *default_value);
extern int16					marshal_int16_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int16 default_return_value, uint32 unit, char *comment, int16 *min_max_range, int16 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int16_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int16_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int16_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int16_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int16_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int16 *values, uint vector_length, uint32 unit, char *comment, int16 *min_max_range, int16 *default_value);
extern MarshalAccessReturnCode	marshal_int16_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int16 *values, uint vector_length, uint32 unit, char *comment, int16 *min_max_range, int16 *default_value);
extern MarshalAccessReturnCode	marshal_int16_index_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int16 value);
extern int16					marshal_int16_index_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int16_index_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int16 value);
extern int16					marshal_int16_index_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int16_index_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int16 value, uint32 unit, char *comment, int16 *min_max_range, int16 *default_value);
extern int16					marshal_int16_index_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int16 default_return_value, uint32 unit, char *comment, int16 *min_max_range, int16 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int16_index_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int16_index_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int16_index_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int16_index_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int16_index_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int16 *values, uint vector_length, uint32 unit, char *comment, int16 *min_max_range, int16 *default_value);
extern MarshalAccessReturnCode	marshal_int16_index_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int16 *values, uint vector_length, uint32 unit, char *comment, int16 *min_max_range, int16 *default_value);

extern MarshalAccessReturnCode	marshal_int32_root_set(MarshalHandleHeader *h, char *name, int32 value);
extern int32					marshal_int32_root_get(MarshalHandleHeader *h, char *name, int32 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int32_root_set_create(MarshalHandleHeader *h, char *name, int32 value);
extern int32					marshal_int32_root_get_create(MarshalHandleHeader *h, char *name, int32 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int32_root_set_create_detailed(MarshalHandleHeader *h, char *name, int32 value, uint32 unit, char *comment, int32 *min_max_range, int32 *default_value);
extern int32					marshal_int32_root_get_create_detailed(MarshalHandleHeader *h, char *name, int32 default_return_value, uint32 unit, char *comment, int32 *min_max_range, int32 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int32_root_vector_set(MarshalHandleHeader *h, char *name, int32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int32_root_vector_get(MarshalHandleHeader *h, char *name, int32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int32_root_vector_set_create(MarshalHandleHeader *h, char *name, int32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int32_root_vector_get_create(MarshalHandleHeader *h, char *name, int32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int32_root_vector_set_create_detailed(MarshalHandleHeader *h, char *name, int32 *values, uint vector_length, uint32 unit, char *comment, int32 *min_max_range, int32 *default_value);
extern MarshalAccessReturnCode	marshal_int32_root_vector_get_create_detailed(MarshalHandleHeader *h, char *name, int32 *values, uint vector_length, uint32 unit, char *comment, int32 *min_max_range, int32 *default_value);
extern MarshalAccessReturnCode	marshal_int32_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int32 value);
extern int32					marshal_int32_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int32 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int32_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int32 value);
extern int32					marshal_int32_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int32 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int32_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int32 value, uint32 unit, char *comment, int32 *min_max_range, int32 *default_value);
extern int32					marshal_int32_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int32 default_return_value, uint32 unit, char *comment, int32 *min_max_range, int32 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int32_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int32_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int32_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int32_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int32_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int32 *values, uint vector_length, uint32 unit, char *comment, int32 *min_max_range, int32 *default_value);
extern MarshalAccessReturnCode	marshal_int32_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int32 *values, uint vector_length, uint32 unit, char *comment, int32 *min_max_range, int32 *default_value);
extern MarshalAccessReturnCode	marshal_int32_index_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int32 value);
extern int32					marshal_int32_index_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int32 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int32_index_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int32 value);
extern int32					marshal_int32_index_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int32 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int32_index_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int32 value, uint32 unit, char *comment, int32 *min_max_range, int32 *default_value);
extern int32					marshal_int32_index_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int32 default_return_value, uint32 unit, char *comment, int32 *min_max_range, int32 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int32_index_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int32_index_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int32_index_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int32_index_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int32_index_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int32 *values, uint vector_length, uint32 unit, char *comment, int32 *min_max_range, int32 *default_value);
extern MarshalAccessReturnCode	marshal_int32_index_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int32 *values, uint vector_length, uint32 unit, char *comment, int32 *min_max_range, int32 *default_value);

extern MarshalAccessReturnCode	marshal_int64_root_set(MarshalHandleHeader *h, char *name, int64 value);
extern int64					marshal_int64_root_get(MarshalHandleHeader *h, char *name, int64 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int64_root_set_create(MarshalHandleHeader *h, char *name, int64 value);
extern int64					marshal_int64_root_get_create(MarshalHandleHeader *h, char *name, int64 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int64_root_set_create_detailed(MarshalHandleHeader *h, char *name, int64 value, uint32 unit, char *comment, int64 *min_max_range, int64 *default_value);
extern int64					marshal_int64_root_get_create_detailed(MarshalHandleHeader *h, char *name, int64 default_return_value, uint32 unit, char *comment, int64 *min_max_range, int64 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int64_root_vector_set(MarshalHandleHeader *h, char *name, int64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int64_root_vector_get(MarshalHandleHeader *h, char *name, int64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int64_root_vector_set_create(MarshalHandleHeader *h, char *name, int64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int64_root_vector_get_create(MarshalHandleHeader *h, char *name, int64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int64_root_vector_set_create_detailed(MarshalHandleHeader *h, char *name, int64 *values, uint vector_length, uint32 unit, char *comment, int64 *min_max_range, int64 *default_value);
extern MarshalAccessReturnCode	marshal_int64_root_vector_get_create_detailed(MarshalHandleHeader *h, char *name, int64 *values, uint vector_length, uint32 unit, char *comment, int64 *min_max_range, int64 *default_value);
extern MarshalAccessReturnCode	marshal_int64_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int64 value);
extern int64					marshal_int64_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int64 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int64_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int64 value);
extern int64					marshal_int64_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int64 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int64_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int64 value, uint32 unit, char *comment, int64 *min_max_range, int64 *default_value);
extern int64					marshal_int64_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int64 default_return_value, uint32 unit, char *comment, int64 *min_max_range, int64 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int64_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int64_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int64_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int64_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int64_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int64 *values, uint vector_length, uint32 unit, char *comment, int64 *min_max_range, int64 *default_value);
extern MarshalAccessReturnCode	marshal_int64_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, int64 *values, uint vector_length, uint32 unit, char *comment, int64 *min_max_range, int64 *default_value);
extern MarshalAccessReturnCode	marshal_int64_index_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int64 value);
extern int64					marshal_int64_index_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int64 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int64_index_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int64 value);
extern int64					marshal_int64_index_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int64 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int64_index_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int64 value, uint32 unit, char *comment, int64 *min_max_range, int64 *default_value);
extern int64					marshal_int64_index_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int64 default_return_value, uint32 unit, char *comment, int64 *min_max_range, int64 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_int64_index_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int64_index_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int64_index_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int64_index_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_int64_index_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int64 *values, uint vector_length, uint32 unit, char *comment, int64 *min_max_range, int64 *default_value);
extern MarshalAccessReturnCode	marshal_int64_index_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, int64 *values, uint vector_length, uint32 unit, char *comment, int64 *min_max_range, int64 *default_value);

extern MarshalAccessReturnCode	marshal_uint8_root_set(MarshalHandleHeader *h, char *name, uint8 value);
extern uint8					marshal_uint8_root_get(MarshalHandleHeader *h, char *name, uint8 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint8_root_set_create(MarshalHandleHeader *h, char *name, uint8 value);
extern uint8					marshal_uint8_root_get_create(MarshalHandleHeader *h, char *name, uint8 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint8_root_set_create_detailed(MarshalHandleHeader *h, char *name, uint8 value, uint32 unit, char *comment, uint8 *min_max_range, uint8 *default_value);
extern uint8					marshal_uint8_root_get_create_detailed(MarshalHandleHeader *h, char *name, uint8 default_return_value, uint32 unit, char *comment, uint8 *min_max_range, uint8 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint8_root_vector_set(MarshalHandleHeader *h, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint8_root_vector_get(MarshalHandleHeader *h, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint8_root_vector_set_create(MarshalHandleHeader *h, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint8_root_vector_get_create(MarshalHandleHeader *h, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint8_root_vector_set_create_detailed(MarshalHandleHeader *h, char *name, uint8 *values, uint vector_length, uint32 unit, char *comment, uint8 *min_max_range, uint8 *default_value);
extern MarshalAccessReturnCode	marshal_uint8_root_vector_get_create_detailed(MarshalHandleHeader *h, char *name, uint8 *values, uint vector_length, uint32 unit, char *comment, uint8 *min_max_range, uint8 *default_value);
extern MarshalAccessReturnCode	marshal_uint8_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 value);
extern uint8					marshal_uint8_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint8_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 value);
extern uint8					marshal_uint8_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint8_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 value, uint32 unit, char *comment, uint8 *min_max_range, uint8 *default_value);
extern uint8					marshal_uint8_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 default_return_value, uint32 unit, char *comment, uint8 *min_max_range, uint8 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint8_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint8_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint8_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint8_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint8_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 *values, uint vector_length, uint32 unit, char *comment, uint8 *min_max_range, uint8 *default_value);
extern MarshalAccessReturnCode	marshal_uint8_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 *values, uint vector_length, uint32 unit, char *comment, uint8 *min_max_range, uint8 *default_value);
extern MarshalAccessReturnCode	marshal_uint8_index_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 value);
extern uint8					marshal_uint8_index_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint8_index_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 value);
extern uint8					marshal_uint8_index_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint8_index_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 value, uint32 unit, char *comment, uint8 *min_max_range, uint8 *default_value);
extern uint8					marshal_uint8_index_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 default_return_value, uint32 unit, char *comment, uint8 *min_max_range, uint8 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint8_index_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint8_index_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint8_index_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint8_index_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint8_index_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 *values, uint vector_length, uint32 unit, char *comment, uint8 *min_max_range, uint8 *default_value);
extern MarshalAccessReturnCode	marshal_uint8_index_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 *values, uint vector_length, uint32 unit, char *comment, uint8 *min_max_range, uint8 *default_value);

extern MarshalAccessReturnCode	marshal_uint16_root_set(MarshalHandleHeader *h, char *name, uint16 value);
extern uint16					marshal_uint16_root_get(MarshalHandleHeader *h, char *name, uint16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint16_root_set_create(MarshalHandleHeader *h, char *name, uint16 value);
extern uint16					marshal_uint16_root_get_create(MarshalHandleHeader *h, char *name, uint16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint16_root_set_create_detailed(MarshalHandleHeader *h, char *name, uint16 value, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern uint16					marshal_uint16_root_get_create_detailed(MarshalHandleHeader *h, char *name, uint16 default_return_value, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint16_root_vector_set(MarshalHandleHeader *h, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint16_root_vector_get(MarshalHandleHeader *h, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint16_root_vector_set_create(MarshalHandleHeader *h, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint16_root_vector_get_create(MarshalHandleHeader *h, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint16_root_vector_set_create_detailed(MarshalHandleHeader *h, char *name, uint16 *values, uint vector_length, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern MarshalAccessReturnCode	marshal_uint16_root_vector_get_create_detailed(MarshalHandleHeader *h, char *name, uint16 *values, uint vector_length, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern MarshalAccessReturnCode	marshal_uint16_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 value);
extern uint16					marshal_uint16_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint16_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 value);
extern uint16					marshal_uint16_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint16_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 value, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern uint16					marshal_uint16_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 default_return_value, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint16_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint16_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint16_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint16_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint16_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 *values, uint vector_length, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern MarshalAccessReturnCode	marshal_uint16_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 *values, uint vector_length, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern MarshalAccessReturnCode	marshal_uint16_index_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 value);
extern uint16					marshal_uint16_index_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint16_index_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 value);
extern uint16					marshal_uint16_index_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint16_index_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 value, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern uint16					marshal_uint16_index_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 default_return_value, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint16_index_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint16_index_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint16_index_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint16_index_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint16_index_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 *values, uint vector_length, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern MarshalAccessReturnCode	marshal_uint16_index_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 *values, uint vector_length, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);

extern MarshalAccessReturnCode	marshal_uint32_root_set(MarshalHandleHeader *h, char *name, uint32 value);
extern uint32					marshal_uint32_root_get(MarshalHandleHeader *h, char *name, uint32 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint32_root_set_create(MarshalHandleHeader *h, char *name, uint32 value);
extern uint32					marshal_uint32_root_get_create(MarshalHandleHeader *h, char *name, uint32 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint32_root_set_create_detailed(MarshalHandleHeader *h, char *name, uint32 value, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value);
extern uint32					marshal_uint32_root_get_create_detailed(MarshalHandleHeader *h, char *name, uint32 default_return_value, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint32_root_vector_set(MarshalHandleHeader *h, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint32_root_vector_get(MarshalHandleHeader *h, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint32_root_vector_set_create(MarshalHandleHeader *h, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint32_root_vector_get_create(MarshalHandleHeader *h, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint32_root_vector_set_create_detailed(MarshalHandleHeader *h, char *name, uint32 *values, uint vector_length, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value);
extern MarshalAccessReturnCode	marshal_uint32_root_vector_get_create_detailed(MarshalHandleHeader *h, char *name, uint32 *values, uint vector_length, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value);
extern MarshalAccessReturnCode	marshal_uint32_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 value);
extern uint32					marshal_uint32_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint32_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 value);
extern uint32					marshal_uint32_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint32_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 value, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value);
extern uint32					marshal_uint32_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 default_return_value, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint32_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint32_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint32_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint32_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint32_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 *values, uint vector_length, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value);
extern MarshalAccessReturnCode	marshal_uint32_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 *values, uint vector_length, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value);
extern MarshalAccessReturnCode	marshal_uint32_index_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 value);
extern uint32					marshal_uint32_index_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint32_index_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 value);
extern uint32					marshal_uint32_index_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint32_index_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 value, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value);
extern uint32					marshal_uint32_index_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 default_return_value, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint32_index_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint32_index_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint32_index_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint32_index_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint32_index_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 *values, uint vector_length, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value);
extern MarshalAccessReturnCode	marshal_uint32_index_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 *values, uint vector_length, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value);

extern MarshalAccessReturnCode	marshal_uint64_root_set(MarshalHandleHeader *h, char *name, uint64 value);
extern uint64					marshal_uint64_root_get(MarshalHandleHeader *h, char *name, uint64 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint64_root_set_create(MarshalHandleHeader *h, char *name, uint64 value);
extern uint64					marshal_uint64_root_get_create(MarshalHandleHeader *h, char *name, uint64 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint64_root_set_create_detailed(MarshalHandleHeader *h, char *name, uint64 value, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value);
extern uint64					marshal_uint64_root_get_create_detailed(MarshalHandleHeader *h, char *name, uint64 default_return_value, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint64_root_vector_set(MarshalHandleHeader *h, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint64_root_vector_get(MarshalHandleHeader *h, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint64_root_vector_set_create(MarshalHandleHeader *h, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint64_root_vector_get_create(MarshalHandleHeader *h, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint64_root_vector_set_create_detailed(MarshalHandleHeader *h, char *name, uint64 *values, uint vector_length, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value);
extern MarshalAccessReturnCode	marshal_uint64_root_vector_get_create_detailed(MarshalHandleHeader *h, char *name, uint64 *values, uint vector_length, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value);
extern MarshalAccessReturnCode	marshal_uint64_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 value);
extern uint64					marshal_uint64_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint64_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 value);
extern uint64					marshal_uint64_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint64_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 value, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value);
extern uint64					marshal_uint64_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 default_return_value, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint64_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint64_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint64_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint64_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint64_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 *values, uint vector_length, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value);
extern MarshalAccessReturnCode	marshal_uint64_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 *values, uint vector_length, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value);
extern MarshalAccessReturnCode	marshal_uint64_index_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 value);
extern uint64					marshal_uint64_index_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint64_index_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 value);
extern uint64					marshal_uint64_index_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint64_index_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 value, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value);
extern uint64					marshal_uint64_index_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 default_return_value, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_uint64_index_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint64_index_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint64_index_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint64_index_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_uint64_index_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 *values, uint vector_length, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value);
extern MarshalAccessReturnCode	marshal_uint64_index_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 *values, uint vector_length, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value);

extern MarshalAccessReturnCode	marshal_bound8_root_set(MarshalHandleHeader *h, char *name, uint8 value);
extern uint8					marshal_bound8_root_get(MarshalHandleHeader *h, char *name, uint8 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound8_root_set_create(MarshalHandleHeader *h, char *name, uint8 value);
extern uint8					marshal_bound8_root_get_create(MarshalHandleHeader *h, char *name, uint8 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound8_root_set_create_detailed(MarshalHandleHeader *h, char *name, uint8 value, uint32 unit, char *comment, double *min_max_range, uint8 *default_value);
extern uint8					marshal_bound8_root_get_create_detailed(MarshalHandleHeader *h, char *name, uint8 default_return_value, uint32 unit, char *comment, double *min_max_range, uint8 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound8_root_vector_set(MarshalHandleHeader *h, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound8_root_vector_get(MarshalHandleHeader *h, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound8_root_vector_set_create(MarshalHandleHeader *h, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound8_root_vector_get_create(MarshalHandleHeader *h, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound8_root_vector_set_create_detailed(MarshalHandleHeader *h, char *name, uint8 *values, uint vector_length, uint32 unit, char *comment, double *min_max_range, uint8 *default_value);
extern MarshalAccessReturnCode	marshal_bound8_root_vector_get_create_detailed(MarshalHandleHeader *h, char *name, uint8 *values, uint vector_length, uint32 unit, char *comment, double *min_max_range, uint8 *default_value);
extern MarshalAccessReturnCode	marshal_bound8_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 value);
extern uint8					marshal_bound8_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound8_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 value);
extern uint8					marshal_bound8_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound8_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 value, uint32 unit, char *comment, double *min_max_range, uint8 *default_value);
extern uint8					marshal_bound8_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 default_return_value, uint32 unit, char *comment, double *min_max_range, uint8 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound8_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound8_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound8_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound8_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound8_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 *values, uint vector_length, uint32 unit, char *comment, double *min_max_range, uint8 *default_value);
extern MarshalAccessReturnCode	marshal_bound8_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint8 *values, uint vector_length, uint32 unit, char *comment, double *min_max_range, uint8 *default_value);
extern MarshalAccessReturnCode	marshal_bound8_index_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 value);
extern uint8					marshal_bound8_index_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound8_index_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 value);
extern uint8					marshal_bound8_index_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound8_index_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 value, uint32 unit, char *comment, double *min_max_range, uint8 *default_value);
extern uint8					marshal_bound8_index_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 default_return_value, uint32 unit, char *comment, double *min_max_range, uint8 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound8_index_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound8_index_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound8_index_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound8_index_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound8_index_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 *values, uint vector_length, uint32 unit, char *comment, double *min_max_range, uint8 *default_value);
extern MarshalAccessReturnCode	marshal_bound8_index_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint8 *values, uint vector_length, uint32 unit, char *comment, double *min_max_range, uint8 *default_value);

extern MarshalAccessReturnCode	marshal_bound16_root_set(MarshalHandleHeader *h, char *name, uint16 value);
extern uint16					marshal_bound16_root_get(MarshalHandleHeader *h, char *name, uint16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound16_root_set_create(MarshalHandleHeader *h, char *name, uint16 value);
extern uint16					marshal_bound16_root_get_create(MarshalHandleHeader *h, char *name, uint16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound16_root_set_create_detailed(MarshalHandleHeader *h, char *name, uint16 value, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern uint16					marshal_bound16_root_get_create_detailed(MarshalHandleHeader *h, char *name, uint16 default_return_value, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound16_root_vector_set(MarshalHandleHeader *h, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound16_root_vector_get(MarshalHandleHeader *h, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound16_root_vector_set_create(MarshalHandleHeader *h, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound16_root_vector_get_create(MarshalHandleHeader *h, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound16_root_vector_set_create_detailed(MarshalHandleHeader *h, char *name, uint16 *values, uint vector_length, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern MarshalAccessReturnCode	marshal_bound16_root_vector_get_create_detailed(MarshalHandleHeader *h, char *name, uint16 *values, uint vector_length, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern MarshalAccessReturnCode	marshal_bound16_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 value);
extern uint16					marshal_bound16_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound16_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 value);
extern uint16					marshal_bound16_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound16_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 value, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern uint16					marshal_bound16_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 default_return_value, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound16_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound16_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound16_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound16_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound16_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 *values, uint vector_length, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern MarshalAccessReturnCode	marshal_bound16_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 *values, uint vector_length, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern MarshalAccessReturnCode	marshal_bound16_index_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 value);
extern uint16					marshal_bound16_index_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound16_index_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 value);
extern uint16					marshal_bound16_index_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound16_index_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 value, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern uint16					marshal_bound16_index_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 default_return_value, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound16_index_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound16_index_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound16_index_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound16_index_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound16_index_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 *values, uint vector_length, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern MarshalAccessReturnCode	marshal_bound16_index_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 *values, uint vector_length, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);

extern MarshalAccessReturnCode	marshal_bound32_root_set(MarshalHandleHeader *h, char *name, uint32 value);
extern uint32					marshal_bound32_root_get(MarshalHandleHeader *h, char *name, uint32 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound32_root_set_create(MarshalHandleHeader *h, char *name, uint32 value);
extern uint32					marshal_bound32_root_get_create(MarshalHandleHeader *h, char *name, uint32 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound32_root_set_create_detailed(MarshalHandleHeader *h, char *name, uint32 value, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value);
extern uint32					marshal_bound32_root_get_create_detailed(MarshalHandleHeader *h, char *name, uint32 default_return_value, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound32_root_vector_set(MarshalHandleHeader *h, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound32_root_vector_get(MarshalHandleHeader *h, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound32_root_vector_set_create(MarshalHandleHeader *h, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound32_root_vector_get_create(MarshalHandleHeader *h, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound32_root_vector_set_create_detailed(MarshalHandleHeader *h, char *name, uint32 *values, uint vector_length, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value);
extern MarshalAccessReturnCode	marshal_bound32_root_vector_get_create_detailed(MarshalHandleHeader *h, char *name, uint32 *values, uint vector_length, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value);
extern MarshalAccessReturnCode	marshal_bound32_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 value);
extern uint32					marshal_bound32_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound32_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 value);
extern uint32					marshal_bound32_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound32_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 value, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value);
extern uint32					marshal_bound32_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 default_return_value, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound32_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound32_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound32_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound32_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound32_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 *values, uint vector_length, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value);
extern MarshalAccessReturnCode	marshal_bound32_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint32 *values, uint vector_length, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value);
extern MarshalAccessReturnCode	marshal_bound32_index_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 value);
extern uint32					marshal_bound32_index_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound32_index_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 value);
extern uint32					marshal_bound32_index_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound32_index_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 value, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value);
extern uint32					marshal_bound32_index_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 default_return_value, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound32_index_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound32_index_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound32_index_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound32_index_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound32_index_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 *values, uint vector_length, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value);
extern MarshalAccessReturnCode	marshal_bound32_index_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint32 *values, uint vector_length, uint32 unit, char *comment, uint32 *min_max_range, uint32 *default_value);

extern MarshalAccessReturnCode	marshal_bound64_root_set(MarshalHandleHeader *h, char *name, uint64 value);
extern uint64					marshal_bound64_root_get(MarshalHandleHeader *h, char *name, uint64 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound64_root_set_create(MarshalHandleHeader *h, char *name, uint64 value);
extern uint64					marshal_bound64_root_get_create(MarshalHandleHeader *h, char *name, uint64 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound64_root_set_create_detailed(MarshalHandleHeader *h, char *name, uint64 value, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value);
extern uint64					marshal_bound64_root_get_create_detailed(MarshalHandleHeader *h, char *name, uint64 default_return_value, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound64_root_vector_set(MarshalHandleHeader *h, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound64_root_vector_get(MarshalHandleHeader *h, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound64_root_vector_set_create(MarshalHandleHeader *h, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound64_root_vector_get_create(MarshalHandleHeader *h, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound64_root_vector_set_create_detailed(MarshalHandleHeader *h, char *name, uint64 *values, uint vector_length, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value);
extern MarshalAccessReturnCode	marshal_bound64_root_vector_get_create_detailed(MarshalHandleHeader *h, char *name, uint64 *values, uint vector_length, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value);
extern MarshalAccessReturnCode	marshal_bound64_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 value);
extern uint64					marshal_bound64_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound64_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 value);
extern uint64					marshal_bound64_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound64_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 value, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value);
extern uint64					marshal_bound64_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 default_return_value, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound64_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound64_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound64_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound64_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound64_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 *values, uint vector_length, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value);
extern MarshalAccessReturnCode	marshal_bound64_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint64 *values, uint vector_length, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value);
extern MarshalAccessReturnCode	marshal_bound64_index_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 value);
extern uint64					marshal_bound64_index_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound64_index_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 value);
extern uint64					marshal_bound64_index_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound64_index_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 value, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value);
extern uint64					marshal_bound64_index_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 default_return_value, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_bound64_index_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound64_index_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound64_index_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound64_index_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_bound64_index_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 *values, uint vector_length, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value);
extern MarshalAccessReturnCode	marshal_bound64_index_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint64 *values, uint vector_length, uint32 unit, char *comment, uint64 *min_max_range, uint64 *default_value);

extern MarshalAccessReturnCode	marshal_real16_root_set(MarshalHandleHeader *h, char *name, uint16 value);
extern uint16					marshal_real16_root_get(MarshalHandleHeader *h, char *name, uint16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real16_root_set_create(MarshalHandleHeader *h, char *name, uint16 value);
extern uint16					marshal_real16_root_get_create(MarshalHandleHeader *h, char *name, uint16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real16_root_set_create_detailed(MarshalHandleHeader *h, char *name, uint16 value, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern uint16					marshal_real16_root_get_create_detailed(MarshalHandleHeader *h, char *name, uint16 default_return_value, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real16_root_vector_set(MarshalHandleHeader *h, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real16_root_vector_get(MarshalHandleHeader *h, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real16_root_vector_set_create(MarshalHandleHeader *h, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real16_root_vector_get_create(MarshalHandleHeader *h, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real16_root_vector_set_create_detailed(MarshalHandleHeader *h, char *name, uint16 *values, uint vector_length, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern MarshalAccessReturnCode	marshal_real16_root_vector_get_create_detailed(MarshalHandleHeader *h, char *name, uint16 *values, uint vector_length, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern MarshalAccessReturnCode	marshal_real16_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 value);
extern uint16					marshal_real16_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real16_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 value);
extern uint16					marshal_real16_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real16_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 value, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern uint16					marshal_real16_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 default_return_value, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real16_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real16_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real16_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real16_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real16_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 *values, uint vector_length, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern MarshalAccessReturnCode	marshal_real16_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, uint16 *values, uint vector_length, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern MarshalAccessReturnCode	marshal_real16_index_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 value);
extern uint16					marshal_real16_index_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real16_index_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 value);
extern uint16					marshal_real16_index_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real16_index_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 value, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern uint16					marshal_real16_index_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 default_return_value, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real16_index_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real16_index_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real16_index_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real16_index_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real16_index_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 *values, uint vector_length, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);
extern MarshalAccessReturnCode	marshal_real16_index_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, uint16 *values, uint vector_length, uint32 unit, char *comment, uint16 *min_max_range, uint16 *default_value);

extern MarshalAccessReturnCode	marshal_real32_root_set(MarshalHandleHeader *h, char *name, float value);
extern float					marshal_real32_root_get(MarshalHandleHeader *h, char *name, float default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real32_root_set_create(MarshalHandleHeader *h, char *name, float value);
extern float					marshal_real32_root_get_create(MarshalHandleHeader *h, char *name, float default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real32_root_set_create_detailed(MarshalHandleHeader *h, char *name, float value, uint32 unit, char *comment, float *min_max_range, float *default_value);
extern float					marshal_real32_root_get_create_detailed(MarshalHandleHeader *h, char *name, float default_return_value, uint32 unit, char *comment, float *min_max_range, float *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real32_root_vector_set(MarshalHandleHeader *h, char *name, float *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real32_root_vector_get(MarshalHandleHeader *h, char *name, float *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real32_root_vector_set_create(MarshalHandleHeader *h, char *name, float *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real32_root_vector_get_create(MarshalHandleHeader *h, char *name, float *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real32_root_vector_set_create_detailed(MarshalHandleHeader *h, char *name, float *values, uint vector_length, uint32 unit, char *comment, float *min_max_range, float *default_value);
extern MarshalAccessReturnCode	marshal_real32_root_vector_get_create_detailed(MarshalHandleHeader *h, char *name, float *values, uint vector_length, uint32 unit, char *comment, float *min_max_range, float *default_value);
extern MarshalAccessReturnCode	marshal_real32_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, float value);
extern float					marshal_real32_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, float default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real32_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, float value);
extern float					marshal_real32_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, float default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real32_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, float value, uint32 unit, char *comment, float *min_max_range, float *default_value);
extern float					marshal_real32_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, float default_return_value, uint32 unit, char *comment, float *min_max_range, float *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real32_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, float *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real32_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, float *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real32_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, float *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real32_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, float *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real32_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, float *values, uint vector_length, uint32 unit, char *comment, float *min_max_range, float *default_value);
extern MarshalAccessReturnCode	marshal_real32_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, float *values, uint vector_length, uint32 unit, char *comment, float *min_max_range, float *default_value);
extern MarshalAccessReturnCode	marshal_real32_index_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, float value);
extern float					marshal_real32_index_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, float default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real32_index_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, float value);
extern float					marshal_real32_index_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, float default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real32_index_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, float value, uint32 unit, char *comment, float *min_max_range, float *default_value);
extern float					marshal_real32_index_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, float default_return_value, uint32 unit, char *comment, float *min_max_range, float *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real32_index_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, float *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real32_index_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, float *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real32_index_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, float *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real32_index_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, float *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real32_index_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, float *values, uint vector_length, uint32 unit, char *comment, float *min_max_range, float *default_value);
extern MarshalAccessReturnCode	marshal_real32_index_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, float *values, uint vector_length, uint32 unit, char *comment, float *min_max_range, float *default_value);

extern MarshalAccessReturnCode	marshal_real64_root_set(MarshalHandleHeader *h, char *name, double value);
extern double					marshal_real64_root_get(MarshalHandleHeader *h, char *name, double default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real64_root_set_create(MarshalHandleHeader *h, char *name, double value);
extern double					marshal_real64_root_get_create(MarshalHandleHeader *h, char *name, double default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real64_root_set_create_detailed(MarshalHandleHeader *h, char *name, double value, uint32 unit, char *comment, double *min_max_range, double *default_value);
extern double					marshal_real64_root_get_create_detailed(MarshalHandleHeader *h, char *name, double default_return_value, uint32 unit, char *comment, double *min_max_range, double *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real64_root_vector_set(MarshalHandleHeader *h, char *name, double *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real64_root_vector_get(MarshalHandleHeader *h, char *name, double *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real64_root_vector_set_create(MarshalHandleHeader *h, char *name, double *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real64_root_vector_get_create(MarshalHandleHeader *h, char *name, double *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real64_root_vector_set_create_detailed(MarshalHandleHeader *h, char *name, double *values, uint vector_length, uint32 unit, char *comment, double *min_max_range, double *default_value);
extern MarshalAccessReturnCode	marshal_real64_root_vector_get_create_detailed(MarshalHandleHeader *h, char *name, double *values, uint vector_length, uint32 unit, char *comment, double *min_max_range, double *default_value);
extern MarshalAccessReturnCode	marshal_real64_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, double value);
extern double					marshal_real64_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, double default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real64_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, double value);
extern double					marshal_real64_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, double default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real64_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, double value, uint32 unit, char *comment, double *min_max_range, double *default_value);
extern double					marshal_real64_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, double default_return_value, uint32 unit, char *comment, double *min_max_range, double *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real64_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, double *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real64_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, double *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real64_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, double *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real64_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, double *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real64_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, double *values, uint vector_length, uint32 unit, char *comment, double *min_max_range, double *default_value);
extern MarshalAccessReturnCode	marshal_real64_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, double *values, uint vector_length, uint32 unit, char *comment, double *min_max_range, double *default_value);
extern MarshalAccessReturnCode	marshal_real64_index_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, double value);
extern double					marshal_real64_index_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, double default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real64_index_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, double value);
extern double					marshal_real64_index_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, double default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real64_index_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, double value, uint32 unit, char *comment, double *min_max_range, double *default_value);
extern double					marshal_real64_index_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, double default_return_value, uint32 unit, char *comment, double *min_max_range, double *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_real64_index_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, double *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real64_index_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, double *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real64_index_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, double *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real64_index_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, double *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_real64_index_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, double *values, uint vector_length, uint32 unit, char *comment, double *min_max_range, double *default_value);
extern MarshalAccessReturnCode	marshal_real64_index_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, double *values, uint vector_length, uint32 unit, char *comment, double *min_max_range, double *default_value);

extern MarshalAccessReturnCode	marshal_boolean_root_set(MarshalHandleHeader *h, char *name, boolean value);
extern boolean					marshal_boolean_root_get(MarshalHandleHeader *h, char *name, boolean default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_boolean_root_set_create(MarshalHandleHeader *h, char *name, boolean value);
extern boolean					marshal_boolean_root_get_create(MarshalHandleHeader *h, char *name, boolean default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_boolean_root_set_create_detailed(MarshalHandleHeader *h, char *name, boolean value, uint32 unit, char *comment, boolean *default_value);
extern boolean					marshal_boolean_root_get_create_detailed(MarshalHandleHeader *h, char *name, boolean default_return_value, uint32 unit, char *comment, boolean *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_boolean_root_vector_set(MarshalHandleHeader *h, char *name, boolean *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_boolean_root_vector_get(MarshalHandleHeader *h, char *name, boolean *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_boolean_root_vector_set_create(MarshalHandleHeader *h, char *name, boolean *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_boolean_root_vector_get_create(MarshalHandleHeader *h, char *name, boolean *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_boolean_root_vector_set_create_detailed(MarshalHandleHeader *h, char *name, boolean *values, uint vector_length, uint32 unit, char *comment, boolean *default_value);
extern MarshalAccessReturnCode	marshal_boolean_root_vector_get_create_detailed(MarshalHandleHeader *h, char *name, boolean *values, uint vector_length, uint32 unit, char *comment, boolean *default_value);
extern MarshalAccessReturnCode	marshal_boolean_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, boolean value);
extern boolean					marshal_boolean_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, boolean default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_boolean_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, boolean value);
extern boolean					marshal_boolean_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, boolean default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_boolean_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, boolean value, uint32 unit, char *comment, boolean *default_value);
extern boolean					marshal_boolean_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, boolean default_return_value, uint32 unit, char *comment, boolean *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_boolean_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, boolean *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_boolean_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, boolean *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_boolean_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, boolean *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_boolean_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, boolean *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_boolean_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, boolean *values, uint vector_length, uint32 unit, char *comment, boolean *default_value);
extern MarshalAccessReturnCode	marshal_boolean_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, char *name, boolean *values, uint vector_length, uint32 unit, char *comment, boolean *default_value);
extern MarshalAccessReturnCode	marshal_boolean_index_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, boolean value);
extern boolean					marshal_boolean_index_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, boolean default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_boolean_index_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, boolean value);
extern boolean					marshal_boolean_index_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, boolean default_return_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_boolean_index_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, boolean value, uint32 unit, char *comment, boolean *default_value);
extern boolean					marshal_boolean_index_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, boolean default_return_value, uint32 unit, char *comment, boolean *default_value, MarshalAccessReturnCode *optional_return_code);
extern MarshalAccessReturnCode	marshal_boolean_index_vector_set(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, boolean *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_boolean_index_vector_get(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, boolean *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_boolean_index_vector_set_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, boolean *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_boolean_index_vector_get_create(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, boolean *values, uint vector_length);
extern MarshalAccessReturnCode	marshal_boolean_index_vector_set_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, boolean *values, uint vector_length, uint32 unit, char *comment, boolean *default_value);
extern MarshalAccessReturnCode	marshal_boolean_index_vector_get_create_detailed(MarshalHandleHeader *h, MarshalAllocationID allocation_id, uint32 index, char *name, boolean *values, uint vector_length, uint32 unit, char *comment, boolean *default_value);
