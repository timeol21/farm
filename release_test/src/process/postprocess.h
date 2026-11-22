
#ifndef CAR_PLATE_DETECT_POSTPROCESS_H
#define CAR_PLATE_DETECT_POSTPROCESS_H

#include <stdint.h>
#include <vector>
#include "../utils/datatype.h"

namespace CarPlateDetect
{
    int GetResult(float **pBlob, std::vector<float> &DetectiontRects, std::vector<std::map<int, KeyPoint>> &keypoints);                                                               
    
    int GetnResultInt8(int8_t **pBlob, std::vector<int> &qnt_zp, std::vector<float> &qnt_scale, std::vector<float> &DetectiontRects, std::vector<std::map<int, KeyPoint>> &keypoints);
}

#endif // CAR_PLATE_DETECT_POSTPROCESS_H
