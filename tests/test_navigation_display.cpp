#include "core/catalog.hpp"
#include "ui/navigation_display_selftest.hpp"
#include <iostream>

int main(int argc,char** argv){try{
    moonflight::Catalog catalog;catalog.load(argc>1?argv[1]:"godot/data");
    std::cout<<moonflight::navigation_display::regression_checks().dump(2)<<'\n';return 0;
}catch(const std::exception& error){std::cerr<<error.what()<<'\n';return 1;}}
