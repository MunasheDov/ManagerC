
#include <string.h>
#include "forge.h"
#define MARSHAL_INTERNAL
#include "marshal.h"





#ifdef SCRIBBLES

struct{
	int x;
	int *(x * 2 + 3)object = (x * 2 + 3);
}Name;


typedef struct{
	uint32 offset;
	uint32 read_type;
	boolean add;
	boolean multiply;
	boolean floating_point;
	void *values;
}MemberCompute;



typedef struct{
	union{
		struct{
			MarshalTypeID type / type_size;
			MemberCompute size_of; /* support flexible array members */
		}type;
		struct{
			uint32 offset;
			uint8 indirection : 2
			uint8 data_compute : 1
			uint8 add_or_subtract : 1
			uint8 mult_or_divide : 1
			uint8 number_of_dimentions : 8
			uint16 original_type : /* will tell us if we need a type compute */
			MemberCompute data_compute;
			MemberCompute type_compute;
			MemberCompute dimensions_compute[dimentions];
		}member;
		struct{
			uint32 offset;
			uint8 indirection : 2
			uint8 number_of_dimentions : 3
			uint8 original_type : 
		}union;
	}type;	
}MemberLayout;

#endif


