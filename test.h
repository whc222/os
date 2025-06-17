/*************************************************************************
	> File Name: test.h
	> Author:Xin 
	> Mail:minilie270@gmail.com
	> Created Time: Wed 04 Jun 2025 05:06:49 PM CST
 ************************************************************************/

#ifndef _TEST_H
#define _TEST_H

#include "include/user/user.h"
#include "include/fs/stat.h"
#include "include/mem.h"

#define TEST_START(name) printf("========== START %s ==========\n", name)
#define TEST_END(name) printf("========== END %s ==========\n", name)

// Commonly used macros for tests
#define assert(cond) do { if (!(cond)) { printf("Assertion failed: %s at %s:%d\n", #cond, __FILE__, __LINE__); exit(1); } } while(0)

#endif
