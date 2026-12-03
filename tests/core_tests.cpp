#include "volume.hpp"
int main(){
 if(dicomnav::volume_bytes(512,512,1000,2)!=524288000ULL) return 1;
 if(dicomnav::volume_bytes(0,512,1,2)) return 2;
 if(dicomnav::volume_bytes(UINT64_MAX,2,1,1)) return 3;
 return 0;
}
