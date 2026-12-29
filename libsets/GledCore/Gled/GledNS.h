// Copyright (C) Matevz Tadel.
// This file is part of Gled.
// SPDX-License-Identifier: LGPL-3.0-or-later

#ifndef GledCore_GledNS_H
#define GledCore_GledNS_H

#include <Gled/GledTypes.h>

class TMessage;
class TDirectory;
class TBuffer;
class TFile;
class TVirtualMutex;

class TClass;
class TRealData;
class TDataMember;

namespace gled {

class Saturn;
class SaturnInfo;
class ZMIR;
class A_Rnr;
class GMutex;

namespace GledViewNS
{
  class MethodInfo;
  class DataMemberInfo;
  class LinkMemberInfo;
  class ClassInfo;
  class LibSetInfo;
}

namespace GledNS
{

  /**************************************************************************/
  // Elements of ClassInfo: Method, DataMember & LinkMember Infos
  /**************************************************************************/

  class ClassInfo;
  class LibSetInfo;

  class InfoBase
  {
  public:
    TString             fName;
    ClassInfo*          fClassInfo;

    InfoBase(const TString& s) : fName(s), fClassInfo(0) {}
    bool operator==(const TString& s) const { return (fName == s); }
  };

  class MethodInfo : public InfoBase
  {
  public:
    MID_t               fMid;
    lStr_t              fContextArgs;
    lStr_t              fArgs;
    lStr_t              fTags;
    bool                bLocal;
    bool                bDetachedExe;
    bool                bMultixDetachedExe;

    MethodInfo(const TString& s, MID_t m) :
      InfoBase(s), fMid(m),
      bDetachedExe(false), bMultixDetachedExe(false)
    {}
    ZMIR* MakeMir(ZGlass* a, ZGlass* b=0, ZGlass* g=0);
    void  ImprintMir(ZMIR& mir) const;
    void  StreamIds(TBuffer& b) const;
  };

  class DataMemberInfo : public InfoBase
  {
  public:
    TString             fPrefix;
    TString             fType;
    MethodInfo*         fSetMethod;
    MethodInfo*         fDeltaMethod;
    TRealData*          fTRealData;
    Long_t              fOffset;        // The member's offset in the class that declares it, when a value of type
                                        // fType, without const and &, lives there; else -1.
    Double_t            fMin, fMax;     // The ends of the member's -range, when both are constants; else 0.
                                        // A generated set method clamps to them; a hand-written one may not.

    DataMemberInfo(const TString& s) :
      InfoBase(s), fSetMethod(0), fDeltaMethod(0), fTRealData(0),
      fOffset(-1), fMin(0), fMax(0) {}

    TString CName();
    TString FullName();
    TString FullCName();

    // The member's address in the lens; valid only when fOffset >= 0. A glass inherits from one glass, as its
    // first base, so ZGlass and every glass a lens is made of start where the lens does.
    void*   Address(ZGlass* lens) const;

    TRealData*   GetTRealData();
    TDataMember* GetTDataMember();
  };

  class LinkMemberInfo : public DataMemberInfo
  {
  public:
    LinkMemberInfo(const TString& s) : DataMemberInfo(s) {}
  };

  class EnumEntry
  {
  public:
    TString   fName;
    TString   fLabel;
    Int_t     fValue;

    EnumEntry(const TString& n, const TString& l, Int_t v) :
      fName(n), fLabel(l), fValue(v) {}
  };

  typedef std::vector<EnumEntry>           vEnumEntry_t;
  typedef std::vector<EnumEntry>::iterator vEnumEntry_i;

  class EnumInfo : public InfoBase
  {
  public:
    vEnumEntry_t  fEntries;
    Int_t         fMaxLabelWidth;

    EnumInfo(const TString& s, Int_t size);

    void AddEntry(const TString& n, const TString& l, Int_t v);

    EnumEntry* FindEntry(const TString& name);
  };


  // List typedefs

  typedef std::list<MethodInfo*>                        lpMethodInfo_t;
  typedef std::list<MethodInfo*>::iterator              lpMethodInfo_i;

  typedef std::list<DataMemberInfo*>                    lpDataMemberInfo_t;
  typedef std::list<DataMemberInfo*>::iterator  lpDataMemberInfo_i;

  typedef std::list<LinkMemberInfo*>                    lpLinkMemberInfo_t;
  typedef std::list<LinkMemberInfo*>::iterator  lpLinkMemberInfo_i;

  typedef std::list<EnumInfo*>                  lpEnumInfo_t;
  typedef std::list<EnumInfo*>::iterator                lpEnumInfo_i;

  typedef std::unordered_map<MID_t, MethodInfo*>           hMid2pMethodInfo_t;
  typedef std::unordered_map<MID_t, MethodInfo*>::iterator hMid2pMethodInfo_i;


  /**************************************************************************/
  /**************************************************************************/

  class ClassInfo : public InfoBase
  {
  public:
    FID_t                       fFid;
    LibSetInfo*                 fLibSetInfo;

    TString                     fParentName;
    ClassInfo*                  fParentCI;

    lpMethodInfo_t              fMethodList;
    lpDataMemberInfo_t          fDataMemberList;
    lpLinkMemberInfo_t          fLinkMemberList;
    lpEnumInfo_t                fEnumList;
    hMid2pMethodInfo_t          fMethodHash;

    TString                     fRendererGlass;
    ClassInfo*                  fRendererCI;

    GledViewNS::ClassInfo*      fViewPart;

    //----------------------------------------------------------------

    ClassInfo(const TString& s, FID_t f) :
      InfoBase(s),
      fFid(f), fLibSetInfo(0), fParentCI(0),
      fRendererCI(0),
      fViewPart(0),
      fTClass(0)
    {}

    lpDataMemberInfo_t* ProduceFullDataMemberInfoList();
    lpLinkMemberInfo_t* ProduceFullLinkMemberInfoList();

    MethodInfo*         FindMethodInfo    (MID_t mid);
    MethodInfo*         FindMethodInfo    (const TString& name, bool recurse, bool throwp=true);
    DataMemberInfo*     FindDataMemberInfo(const TString& name, bool recurse, bool throwp=true);
    LinkMemberInfo*     FindLinkMemberInfo(const TString& name, bool recurse, bool throwp=true);
    EnumInfo*           FindEnumInfo      (const TString& name, bool recurse, bool throwp=true);

    LibSetInfo*         GetLibSetInfo();
    ClassInfo*          GetParentCI();

    ClassInfo*          GetRendererCI();
    A_Rnr*              SpawnRnr(const TString& rnr, ZGlass* g);

    TClass* fTClass;
    TClass* GetTClass();
  };

  /**************************************************************************/
  // LibSet
  /**************************************************************************/

  // Demangler/Constructor functions
  typedef void    (*Libset_Mir_Exec_foo)  (ZGlass*, ZMIR&);
  typedef ZGlass* (*Lens_Constructor_foo) (CID_t);
  typedef bool    (*Is_A_Glass_foo)       (ZGlass*, CID_t);
  typedef A_Rnr*  (*A_Rnr_Creator_foo)    (ZGlass*, CID_t);

  typedef std::unordered_map<CID_t, ClassInfo*>                  hCid2pCI_t;
  typedef std::unordered_map<CID_t, ClassInfo*>::iterator                hCid2pCI_i;

  typedef std::unordered_map<TString, A_Rnr_Creator_foo>                 hRnr2RCFoo_t;
  typedef std::unordered_map<TString, A_Rnr_Creator_foo>::iterator hRnr2RCFoo_i;

  class LibSetInfo : public InfoBase
  {
  public:
    LID_t               fLid;
    const char**        fDeps;

    hCid2pCI_t          Cid2CInfo;
    hRnr2RCFoo_t        Rnr2RCFoo;

    Libset_Mir_Exec_foo         fLME_Foo;
    Lens_Constructor_foo        fLC_Foo;
    Is_A_Glass_foo              fISA_Foo;

    GledViewNS::LibSetInfo*     fViewPart;

    //--------------------------------------------------------------

    LibSetInfo(const TString& s, LID_t lid) :
      InfoBase(s), fLid(lid) , fViewPart(0)
    {}

    ClassInfo* FindClassInfo(CID_t cid);
    ClassInfo* FirstClassInfo();
  };

  typedef std::list<LibSetInfo*>                                lpLSI_t;
  typedef std::list<LibSetInfo*>::iterator                      lpLSI_i;


  typedef std::unordered_map<LID_t, LibSetInfo*>                        hLid2pLSI_t;
  typedef std::unordered_map<LID_t, LibSetInfo*>::iterator      hLid2pLSI_i;

  /**************************************************************************/
  // Hashes of Dependencies and various ID/Name demanglers
  /**************************************************************************/

  typedef std::unordered_map<TString, LID_t>            hName2Lid_t;
  typedef std::unordered_map<TString, LID_t>::iterator  hName2Lid_i;
  typedef std::unordered_map<TString, FID_t>            hName2Fid_t;
  typedef std::unordered_map<TString, FID_t>::iterator  hName2Fid_i;


  // Inquiries

  LibSetInfo* FindLibSetInfo(LID_t lid);
  LibSetInfo* FindLibSetInfo(const TString& lib_set);
  void        ProduceLibSetInfoList(lpLSI_t& li_list);
  ClassInfo*  FindClassInfo(FID_t fid);
  ClassInfo*  FindClassInfo(const TString& name);
  FID_t       FindClassID(const TString& name);

  MethodInfo*     DeduceMethodInfo(ZGlass* alpha, const TString& name);
  DataMemberInfo* DeduceDataMemberInfo(ZGlass* alpha, const TString& name);

  // Renderers

  extern std::set<TString>      RnrNames;

  void BootstrapRnrSet(const TString& libset, LID_t id,
                       const TString& rnr,  A_Rnr_Creator_foo rfoo);

  TString FabricateRnrLibName(const TString& libset, const TString& rnr);
  TString FabricateRnrInitFoo(const TString& libset, const TString& rnr);

  void AssertRenderers();
  void AddRenderer(const TString& rnr);

  A_Rnr* SpawnRnr(const TString& rnr, ZGlass* d, FID_t fid);

  /**************************************************************************/
  /**************************************************************************/

  extern TDirectory* GledRoot;
  // current File, Directory
  void InitFD(TFile* file, TDirectory* dir);
  void PushFD();
  void PopFD();

  // Message Types
  enum MessageTypes_e
  {
    // MIR types
    MT_Beam            = 12000, // Directed MIR
    MT_Flare,                   // Broadcasted MIR

    // Saturn, Eye -> Saturn communication
    MT_GledProtocol    = 12010, //
    MT_ProtocolMismatch,        //
    MT_QueryFFID,               //
    MT_MEE_Connect,             //
    MT_MEE_Authenticate,        //

    MT_MEE_ConnectionGranted,   // Followed by MEE specific data
    MT_MEE_AuthRequested,       // Followed by hostname, port, conn_id
    MT_MEE_ConnectionDenied,    // Followed by TString

    MT_Auth_Challenge,          // challenge + pub key of SunAbsolute
    MT_Auth_ChallengeResponse,  // challenge response

    // Saturn -> Eye communication does not use TMessage (anymore).
  };

  Int_t LoadSoSet(const TString& lib_set);
  Int_t InitSoSet(const TString& lib_set);
  Int_t LoadSo(const TString& full_lib_name);
  void* FindSymbol(const TString& sym);

  void  BootstrapSoSet(LibSetInfo* lsi);

  bool  IsLoaded(const TString& lib_set);
  bool  IsLoaded(LID_t lid);

  // The glue of a libset queues it when its library is loaded, by any path;
  // ZQueen::CheckIn() drains the queue through Gled::LoadLibSet().
  void  PushPendingLibSet(const char* lib_set);
  void  DrainPendingLibSets();

  void  ShutdownLibSet(const TString& lib_set);
  void  ShutdownLibSets();

  // ----------------------------------------------------------------

  void  BootstrapClass(ClassInfo* ci);

  TString FabricateLibName(const TString& libset);
  TString FabricateInitFoo(const TString& libset);
  TString FabricateUserInitFoo(const TString& libset);
  TString FabricateUserShutdownFoo(const TString& libset);

  ZGlass* ConstructLens(FID_t fid);
  bool    IsA(ZGlass* glass, FID_t fid);

  TVirtualMutex* GetCINTMutex();
  void    LockCINT();
  void    UnlockCINT();

  ZGlass* CastID2Lens(ID_t id);
  ID_t    CastLens2ID(ZGlass* lens);
  void*   CastID2VoidPtr(ID_t id);
  ID_t    CastVoidPtr2ID(void* ptr);

  void    StreamLens(TBuffer& b, ZGlass* lens);
  ZGlass* StreamLens(TBuffer& b);
  void    WriteLensID(TBuffer& b, ZGlass* lens);
  ID_t    ReadLensID(TBuffer& b);
  ZGlass* ReadLensIDAsPtr(TBuffer& b);

  // Defined in ZGlass.h
  // template <class GLASS> GLASS StreamLensByGlass(TBuffer& b) { ... }
  

  /**************************************************************************/
  // Value-type peek and MIR-poke
  /**************************************************************************/

  Double_t peek_value(void* addr, Int_t type);
  void     stream_value(TBuffer& b, Int_t type, Double_t value);

  // Gives peek_value's type code when type, a DataMemberInfo's fType, is Float_t, int or another name in its
  // table of number types that a Double_t holds exactly. Gives 0 for any other, such as Bool_t or ID_t.
  Int_t    numeric_type(const TString& type);
  // Gives the limits of a type code from numeric_type, and whether the type is integral.
  void     numeric_type_limits(Int_t type, Double_t& min, Double_t& max, bool& integral);

  /**************************************************************************/
  // Simple TString parser
  /**************************************************************************/


  int  split_string(const TString& s, Ssiz_t start, Ssiz_t end,
                    lStr_t& l, char c=0);
  int  split_string(const TString& s, lStr_t& l, char c=0);
  int  split_string(const TString& s, lStr_t& l, const TString& ptr);
  void deparen_string(const TString& in, TString& n, TString& a,
                      const TString& ops="([{", bool no_parens_ok=false);

  TString join_strings(const TString& sep, lStr_t& list);

  void   remove_whitespace(TString& s);
  Ssiz_t find_first_of(const TString& s, const char* accept, Ssiz_t i=0);

  TString pathname_make_hidden_file(const TString& path);

  // Function argument parsing, type converters

  void split_argument(const TString& arg,
                      TString& type, TString& name, TString& def);
  void unrefptrconst_type(TString& type);

  // url_tokenizator

  class url_token : public TString
  {
  public:
    enum type_e { null, link_sel, list_sel };
  protected:
    type_e m_type;
  public:
    url_token(type_e t=null) : TString(), m_type(t) {}
    url_token(const TString& s, type_e t=null) : TString(s), m_type(t) {}

    type_e type() const { return m_type; }
    void type(type_e t) { m_type = t; }
  };

  int tokenize_url(const TString& url, std::list<url_token>& l);

  TString get_uuid_string();



/**************************************************************************/
// Inlines
/**************************************************************************/

inline ZGlass* CastID2Lens(ID_t id)
{
  char* ptr = 0; ptr += id;
  return (ZGlass*)ptr;
}

inline ID_t CastLens2ID(ZGlass* lens)
{
  return (ID_t) ((char*)lens - (char*)0);
}

inline void* CastID2VoidPtr(ID_t id)
{
  char* ptr = 0; ptr += id;
  return (void*)ptr;
}

inline ID_t CastVoidPtr2ID(void* ptr)
{
  return (ID_t) ((char*)ptr - (char*)0);
}

inline void* DataMemberInfo::Address(ZGlass* lens) const
{
  return (char*) lens + fOffset;
}

} // namespace GledNS

} // endnamespace gled

#endif
