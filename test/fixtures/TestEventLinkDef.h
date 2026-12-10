#ifdef __CLING__
#pragma link off all globals;
#pragma link off all classes;
#pragma link off all functions;
#pragma link C++ class TestBase + ;
#pragma link C++ enum TestKind;
#pragma link C++ class TestParam + ;
#pragma link C++ class TestHit + ;
#pragma link C++ class TestGroup + ;
#pragma link C++ class TestLayer + ;
#pragma link C++ class TestPoint + ;
#pragma link C++ class TestCustom - ;
#pragma link C++ class std::vector < Float_t> + ;
#pragma link C++ class std::vector < Short_t> + ;
#pragma link C++ class std::vector < TestParam> + ;
#pragma link C++ class std::vector < TestHit> + ;
#pragma link C++ class std::vector < TestGroup> + ;
#pragma link C++ class std::vector < TestLayer> + ;
#pragma link C++ class std::map < Double_t, Double_t> + ;
#pragma link C++ class std::set < Int_t> + ;
#pragma link C++ class std::pair < Double_t, Int_t> + ;
#pragma link C++ class std::vector < std::pair < Double_t, Int_t>> + ;
#pragma link C++ class std::vector < std::vector < std::pair < Double_t, Int_t>>> + ;
#pragma link C++ class TestDetector + ;
#pragma link C++ class std::vector < TestDetector> + ;
#pragma link C++ class TestSetup + ;
#pragma link C++ class TestEvent + ;
#endif
