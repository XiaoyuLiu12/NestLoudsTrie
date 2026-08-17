#include "nlt_leveldb_index.h"

int main(void)
{
    nlt_leveldb_build_options_t options;
    nlt_leveldb_build_options_init(&options);
    return options.nest_level == 0;
}
