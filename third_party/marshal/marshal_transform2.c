
#include <string.h>
#include "forge.h"
#include "marshal.h"

typedef struct{
	uint data;
}MarshalRegisters;

/*

Unions can be struct swith a flag.
 
Idems:  

typedef{
	enum type;
	union{
	};
}Data;

typedef{
	enum type;
	void *pointer;
}Data;

typedef{
	uint count;
	float array[];
}Data;

typedef{
	enum type;
	void *next;
}Data;


recursive structs / unions

Alloc list:

Lets make a match list.

Syntax:
enum <type optional> <name>{
	ENUM_NAME = <value>,
}<name>

union <name>{
	UNION_TYPE ignore garbage = <value optional>,
}<name>

struct <name>{
	TYPE (*)NAME[ARRAY / Length][ARRAY / Length] = (x / 3) {init values} #unit  comment ;
}<name>

*/



