// Right, up and forward of the shadow faces: +x, -x, +y, -y, +z, -z.
const mat3 FACES[6] = mat3[6](
    mat3(0,0,-1, 0,1,0, 1,0,0), mat3(0,0,1, 0,1,0, -1,0,0),
    mat3(1,0,0, 0,0,-1, 0,1,0), mat3(1,0,0, 0,0,1, 0,-1,0),
    mat3(1,0,0, 0,1,0, 0,0,1), mat3(-1,0,0, 0,1,0, 0,0,-1));
