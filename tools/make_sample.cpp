#include <BRepBuilderAPI_MakePolygon.hxx>
#include <BRepBuilderAPI_MakeFace.hxx>
#include <BRep_Builder.hxx>
#include <TopoDS_Shell.hxx>
#include <TopoDS_Solid.hxx>
#include <STEPControl_Writer.hxx>
#include <gp_Pnt.hxx>
int main(int argc,char** argv){
 if(argc!=2)return 2;
 gp_Pnt points[]={{0,0,0},{80,0,0},{0,60,0},{0,0,40}};
 int faces[][3]={{0,2,1},{0,1,3},{0,3,2},{1,2,3}};
 BRep_Builder builder;TopoDS_Shell shell;builder.MakeShell(shell);
 for(auto& face:faces){BRepBuilderAPI_MakePolygon poly;for(int index:face)poly.Add(points[index]);poly.Close();BRepBuilderAPI_MakeFace f(poly.Wire());if(!f.IsDone())return 3;builder.Add(shell,f.Face());}
 shell.Closed(true);TopoDS_Solid solid;builder.MakeSolid(solid);builder.Add(solid,shell);
 STEPControl_Writer writer;if(writer.Transfer(solid,STEPControl_AsIs)!=IFSelect_RetDone)return 4;
 return writer.Write(argv[1])==IFSelect_RetDone?0:5;
}
