# Copyright (C) Matevz Tadel.
# This file is part of Gled.
# SPDX-License-Identifier: LGPL-3.0-or-later

=head1 Widgets of Geom1 libset

=cut

package GLED::Widgets;

########################################################################

package GLED::Widgets::HVector4D; @ISA = ('GLED::Widgets');

sub new {
  my $proto = shift;
  my $S = $proto->SUPER::new(@_);
  $S->{Type} = "HVector4D";
  $S->{Widget} = "Fl_Vector4";
  $S->{Include} = "FL/Fl_Vector4.h";
  $S->{LabelP}       = "true";
  $S->{LabelInsideP} = "false";
  $S->{CanResizeP}   = "true";
  $S->{-width} = 28 unless exists $S->{-width};
  $S->{-height} = 1 unless exists $S->{-height};
  return $S;
}

sub make_widget {
  my $S=shift;
  return $S->make_widget_A() . $S->make_widget_B();
}

sub make_cxx_cb {
  my $S = shift;
  my $r = "void ${::CLASSNAME}View::$S->{Methodbase}_Callback($S->{Widget}* o) {\n";
  if($S->{-const}) {
    $r .= "  $S->{Methodbase}_Update(o)\n;";
  } else {
    $r .= <<"fnord";
  Eye* e = (mView->fImg) ? mView->fImg->fEye : 0;
  if(e) {
    std::unique_ptr<ZMIR> _m( mIdol->S_Set$S->{Methodbase}(HVector4D(o->x(),o->y(),o->z(),o->t())) );
    e->Send(*_m);
    SetUpdateTimer();
  } else {
    mIdol->Set$S->{Methodbase}(HVector4D(o->x(),o->y(),o->z(),o->t()));
  }
fnord
  }
  return $r . "}\n\n";
}

sub make_weed_update {
  my $S = shift;
  $S->make_weed_update_A() .
    "  const HVector4D& v = mIdol->Ref$S->{Methodbase}();\n" .
    "  w->set(v.x, v.y, v.z, v.t);\n" .
  $S->make_weed_update_B();
}

########################################################################

1;
